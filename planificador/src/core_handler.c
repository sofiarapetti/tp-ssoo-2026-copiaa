#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>
#include <string.h>
#include "core_handler.h"
#include "planificador.h"
#include "servicios.h"

typedef struct {
    int socket;
    int job_liberado;
    uint32_t jid;
    pthread_mutex_t mutex_flag;   // protege el flag Y las escrituras al socket
} contexto_hilo_core_t;

typedef struct {
    char* nombre_syscall;
    t_job* job;
    char* nombre_cp;
    t_list* pares;
} peticion_cp_t;

typedef struct {
    t_job* job;
    uint32_t nro_pagina;
} peticion_pf_t;

static void* temporizador_quantum(void* arg) {
    contexto_hilo_core_t* ctx = (contexto_hilo_core_t*) arg;
    usleep(g_rr_quantum * 1000);

    pthread_mutex_lock(&ctx->mutex_flag);
    if (!ctx->job_liberado) {
        codigo_operacion_e interrupcion = FIN_DE_QUANTUM;
        enviar_paquete_seguro(ctx->socket, &interrupcion, sizeof(codigo_operacion_e));
    }
    pthread_mutex_unlock(&ctx->mutex_flag);
    return NULL;
}

static t_list* recibir_pares_memoria(int socket_core) {
    t_list* lista = list_create();
    uint32_t cantidad = 0;
    if (recibir_paquete_seguro(socket_core, &cantidad, sizeof(uint32_t)) <= 0) return lista;
    
    for (uint32_t i = 0; i < cantidad; i++) {
        uint32_t par_raw[2] = {0, 0};
        if (recibir_paquete_seguro(socket_core, par_raw, sizeof(par_raw)) <= 0)
            break;
        
        par_memoria_t* par = malloc(sizeof(par_memoria_t));
        par->direccion_fisica = par_raw[0];
        par->tamanio = par_raw[1];
        list_add(lista, par);
    }
    return lista;
}

static uint32_t extraer_tamanio_asignacion(t_job* job, uint32_t dir_logica) {
    for (int i = 0; i < list_size(job->asignaciones_memoria); i++) {
        t_asignacion_memoria* asig = list_get(job->asignaciones_memoria, i);
        if (asig->dir_logica == dir_logica) {
            uint32_t tamanio = asig->tamanio;
            list_remove_and_destroy_element(job->asignaciones_memoria, i, free);
            return tamanio;
        }
    }
    return 0;
}

static void atender_syscall_no_bloqueante(contexto_hilo_core_t* cx, t_job* job, contexto_ejecucion_t* ctx) {
    char buffer[256];
    strncpy(buffer, ctx->parametros_de_la_syscall, sizeof(buffer) - 1);
    buffer[sizeof(buffer) - 1] = '\0';
    char* resto = NULL;
    char* nombre = strtok_r(buffer, " ", &resto);

    job->cant_syscalls++;
    log_info(logger_planificador, "## (%u) - Solicitó syscall: %s", job->jid, nombre ? nombre : "");

    uint32_t respuesta = 0;
    
    if (nombre != NULL) {
        if (strcmp(nombre, "INIT_JOB") == 0 && resto && *resto) {
            respuesta = planificador_agregar_job_new(resto);

        } else if (strcmp(nombre, "ALLOC") == 0 && resto && *resto) {
            uint32_t tamanio = (uint32_t) strtoul(resto, NULL, 10);
            respuesta = placa_asignar_espacio(job->jid, tamanio);

            if (respuesta != RESPUESTA_ERROR_PLACA) {
                t_asignacion_memoria* asig = malloc(sizeof(t_asignacion_memoria));
                asig->dir_logica = respuesta;
                asig->tamanio = tamanio;
                list_add(job->asignaciones_memoria, asig);

                job->memoria_dinamica_actual += tamanio;
                if (job->memoria_dinamica_actual > job->memoria_dinamica_maxima) {
                    job->memoria_dinamica_maxima = job->memoria_dinamica_actual;
                }
            }

        } else if (strcmp(nombre, "FREE") == 0 && resto && *resto) {
            uint32_t dir_logica = (uint32_t) strtoul(resto, NULL, 10);
            uint32_t tamanio_liberar = extraer_tamanio_asignacion(job, dir_logica);

            uint32_t resultado = placa_liberar_espacio(job->jid, dir_logica, tamanio_liberar);
            if (resultado != RESPUESTA_ERROR_PLACA) {
                if (job->memoria_dinamica_actual >= tamanio_liberar) {
                    job->memoria_dinamica_actual -= tamanio_liberar;
                } else {
                    job->memoria_dinamica_actual = 0;
                }
            }
            respuesta = resultado;
        }
    }

    char paquete[sizeof(codigo_operacion_e) + sizeof(uint32_t)];
    codigo_operacion_e op = RESPUESTA_SYSCALL;
    memcpy(paquete, &op, sizeof(codigo_operacion_e));
    memcpy(paquete + sizeof(codigo_operacion_e), &respuesta, sizeof(uint32_t));

    pthread_mutex_lock(&cx->mutex_flag);
    enviar_paquete_seguro(cx->socket, paquete, sizeof(paquete));
    pthread_mutex_unlock(&cx->mutex_flag);
}

static uint32_t calcular_tamanio_pares(t_list* pares) {
    uint32_t total = 0;
    for (int i = 0; i < list_size(pares); i++) {
        par_memoria_t* par = list_get(pares, i);
        total += par->tamanio;
    }
    return total;
}

static void* hilo_atender_checkpoint(void* arg) {
    peticion_cp_t* pet = (peticion_cp_t*) arg;
    t_job* job = pet->job;

    if (strcmp(pet->nombre_syscall, "SAVE_CHECKPOINT") == 0) {
        uint32_t total = calcular_tamanio_pares(pet->pares);
        unsigned char* buffer = malloc(total);
        uint32_t offset = 0;
        bool lectura_ok = true;

        // 1. Juntamos todos los fragmentos de memoria física en un solo buffer
        for (int i = 0; i < list_size(pet->pares); i++) {
            par_memoria_t* par = list_get(pet->pares, i);
            void* fragmento = placa_leer_memoria(job->jid, par->direccion_fisica, par->tamanio);
            if (fragmento == NULL) {
                lectura_ok = false;
                break;
            }
            memcpy(buffer + offset, fragmento, par->tamanio);
            offset += par->tamanio;
            free(fragmento);
        }

        // 2. Mandamos a persistir al Storage (solo si se pudo leer todo)
        bool guardado_ok = lectura_ok &&
            storage_guardar_checkpoint(pet->nombre_cp, buffer, total) > 0;
        free(buffer);

        // 3. Con la operación terminada, deslockeamos (haya salido bien o mal)
        placa_deslockear_paginas(job->jid);

        // 4. Recién ahora el Job cambia de estado
        if (guardado_ok) {
            planificador_desbloquear_job(job);
        } else {
            planificador_finalizar_job(job, "ERROR_SAVE_CHECKPOINT");
        }

    } else if (strcmp(pet->nombre_syscall, "LOAD_CHECKPOINT") == 0) {
        uint32_t total = calcular_tamanio_pares(pet->pares);

        // 1. Pedimos el contenido completo al Storage
        unsigned char* buffer = storage_cargar_checkpoint(pet->nombre_cp, total);

        if (buffer != NULL) {
            // 2. Escribimos cada fragmento en las direcciones físicas correspondientes
            uint32_t offset = 0;
            for (int i = 0; i < list_size(pet->pares); i++) {
                par_memoria_t* par = list_get(pet->pares, i);
                placa_escribir_memoria(job->jid, par->direccion_fisica, buffer + offset, par->tamanio);
                offset += par->tamanio;
            }
            free(buffer);

            placa_deslockear_paginas(job->jid);
            planificador_desbloquear_job(job);
        } else {
            // Si no existe en Storage, igual hay que deslockear las páginas antes de finalizar
            placa_deslockear_paginas(job->jid);
            planificador_finalizar_job(job, "ERROR_LOAD_CHECKPOINT");
        }

    } else if (strcmp(pet->nombre_syscall, "DELETE_CHECKPOINT") == 0) {
        // No opera sobre memoria ni finaliza el Job si no existe
        int resultado = storage_eliminar_checkpoint(pet->nombre_cp);
        if (resultado != 0) {
            log_info(logger_planificador, "## (%u) - DELETE_CHECKPOINT: el Checkpoint %s no existe, el Job continúa",
                     job->jid, pet->nombre_cp ? pet->nombre_cp : "(null)");
        }
        planificador_desbloquear_job(job);
    }

    free(pet->nombre_syscall);
    free(pet->nombre_cp);
    list_destroy_and_destroy_elements(pet->pares, free);
    free(pet);
    return NULL;
}

static void atender_checkpoint(char* nombre_syscall, t_job* job, char* nombre_cp, t_list* pares) {
    peticion_cp_t* pet = malloc(sizeof(peticion_cp_t));
    pet->nombre_syscall = strdup(nombre_syscall);
    pet->job = job;
    pet->nombre_cp = nombre_cp ? strdup(nombre_cp) : NULL;
    pet->pares = pares;

    pthread_t hilo;
    pthread_create(&hilo, NULL, hilo_atender_checkpoint, pet);
    pthread_detach(hilo);
}

static void atender_syscall_bloqueante(t_job* job, int socket_core){
    job->cant_syscalls++;

    char buffer[256];
    strncpy(buffer, job->contexto.parametros_de_la_syscall, sizeof(buffer) - 1);
    buffer[sizeof(buffer) - 1] = '\0';

    char* resto = NULL;
    char* nombre_syscall = strtok_r(buffer, " ", &resto);
    if (nombre_syscall == NULL) return;

       log_info(logger_planificador, "## (%u) - Solicitó syscall: %s",
            job->jid, nombre_syscall);

    if (strcmp(nombre_syscall, "EXIT") == 0) {
        planificador_finalizar_job(job, "EXIT");
        return;
    }

    planificador_bloquear_job(job);

    if (servicios_es_servicio(nombre_syscall)) {
        char* nombre_archivo = NULL;
        if (strcmp(nombre_syscall, "LOAD_BATCH") == 0) {
            nombre_archivo = strtok_r(NULL, " ", &resto);
        }
        t_list* pares = recibir_pares_memoria(socket_core);
        servicios_encolar(nombre_syscall, job, nombre_archivo, pares);
        return;
    }

    if (strcmp(nombre_syscall, "SAVE_CHECKPOINT") == 0 ||
        strcmp(nombre_syscall, "LOAD_CHECKPOINT") == 0 ||
        strcmp(nombre_syscall, "DELETE_CHECKPOINT") == 0) {

        char* nombre_cp = strtok_r(NULL, " ", &resto);
        t_list* pares = (strcmp(nombre_syscall, "DELETE_CHECKPOINT") == 0) ? list_create() : recibir_pares_memoria(socket_core);

        atender_checkpoint(nombre_syscall, job, nombre_cp, pares);
        return;
    }

    // Si no fue EXIT, ni un servicio, ni un checkpoint:
    log_error(logger_planificador, "## (%u) - Syscall bloqueante desconocida: %s", job->jid, nombre_syscall);
    planificador_finalizar_job(job, "SYSCALL_DESCONOCIDA");
}

static void* hilo_atender_page_fault(void* arg) {
    peticion_pf_t* pf = (peticion_pf_t*) arg;
    uint32_t respuesta = placa_cargar_pagina(pf->job->jid, pf->nro_pagina);
    if(respuesta == RESPUESTA_ERROR_PLACA){
        log_error(logger_planificador, "## (%u) - Error al cargar página %u en Placa", pf->job->jid, pf->nro_pagina);
        planificador_finalizar_job(pf->job, "ERROR_PAGE_FAULT");
    }
    else{
        planificador_desbloquear_job(pf->job);
    }
    free(pf);
    return NULL;
}

static void atender_page_fault(t_job* job) {
    job->cant_page_faults++;
    uint32_t nro_pagina = (uint32_t) strtoul(job->contexto.parametros_de_la_syscall, NULL, 10);

    planificador_bloquear_job(job);

    peticion_pf_t* pf = malloc(sizeof(peticion_pf_t));
    pf->job = job;
    pf->nro_pagina = nro_pagina;

    pthread_t hilo;
    pthread_create(&hilo, NULL, hilo_atender_page_fault, pf);
    pthread_detach(hilo);
}

void* atender_core(void* socket_core_ptr) {
    int socket_core = *(int*)socket_core_ptr;
    free(socket_core_ptr);

    
    uint32_t tam_nombre = 0;
    if (recibir_paquete_seguro(socket_core, &tam_nombre, sizeof(uint32_t)) > 0) {
        char* nombre_modulo = malloc(tam_nombre);
        if (recibir_paquete_seguro(socket_core, nombre_modulo, tam_nombre) > 0) {
            log_info(logger_planificador, "## Módulo: %s", nombre_modulo);
        }
        free(nombre_modulo);
    }

    while (1) {
        
        t_job* job = planificador_obtener_siguiente_job(socket_core);
        if (job == NULL) break;

        job->socket_core_asignado = socket_core;
        planificador_cambiar_estado(job, ESTADO_EXEC);

        pthread_mutex_lock(&mutex_colas);
        list_add(jobs_exec, job);
        pthread_mutex_unlock(&mutex_colas);

        codigo_operacion_e op_ejecutar = EJECUTAR_JOB;
        enviar_paquete_seguro(socket_core, &op_ejecutar, sizeof(codigo_operacion_e));
        enviar_contexto_por_red(socket_core, &job->contexto);

        
        contexto_hilo_core_t ctx_quantum;
        ctx_quantum.socket = socket_core;
        ctx_quantum.job_liberado = 0;
        ctx_quantum.jid = job->jid;
        pthread_mutex_init(&ctx_quantum.mutex_flag, NULL);

        pthread_t hilo_quantum;
        if (g_algoritmo == ALGO_RR) {
        pthread_create(&hilo_quantum, NULL, temporizador_quantum, &ctx_quantum);
} 

        
        contexto_ejecucion_t* contexto_devuelto;
        while ((contexto_devuelto = recibir_contexto_por_red(socket_core)) != NULL && contexto_devuelto->motivo_del_desalojo == SYSCALL_NO_BLOQUEANTE) {
        atender_syscall_no_bloqueante(&ctx_quantum, job, contexto_devuelto);
        free(contexto_devuelto);
        }

        pthread_mutex_lock(&ctx_quantum.mutex_flag);
        ctx_quantum.job_liberado = 1;
        pthread_mutex_unlock(&ctx_quantum.mutex_flag);

        if (g_algoritmo == ALGO_RR) {
         pthread_cancel(hilo_quantum);
         pthread_join(hilo_quantum, NULL);
}
        pthread_mutex_destroy(&ctx_quantum.mutex_flag);
        

        if (contexto_devuelto == NULL) {
            job->cant_ready_a_exec--;
            
            placa_deslockear_paginas(job->jid);
            pthread_mutex_lock(&mutex_colas);
            list_remove_element(jobs_exec, job);
            planificador_cambiar_estado(job, ESTADO_READY);
            list_add(cola_ready, job);
            pthread_mutex_unlock(&mutex_colas);
            sem_post(&sem_hay_ready);
            break; 
        }

        job->contexto = *contexto_devuelto;
        job->ultimo_tiempo_real_de_ejecucion = obtener_tiempo_actual() - job->tiempo_de_ingreso_exec;
        if(g_algoritmo == ALGO_HRRN){
            job->estimacion_proxima_rafaga = g_HRRN_alpha * job->ultimo_tiempo_real_de_ejecucion + (1-g_HRRN_alpha) * job->estimacion_proxima_rafaga;
        }
        codigo_operacion_e motivo = contexto_devuelto->motivo_del_desalojo;
        free(contexto_devuelto);

        pthread_mutex_lock(&mutex_colas);
        list_remove_element(jobs_exec, job);
        pthread_mutex_unlock(&mutex_colas);

        job->socket_core_asignado = -1;
        
        if (motivo == SYSCALL_BLOQUEANTE) {
            atender_syscall_bloqueante(job, socket_core);
            } 
        else if (motivo == ERROR_PAGE_FAULT) {
            atender_page_fault(job);
        }
        else if (motivo == FIN_DE_QUANTUM) {
            log_info(logger_planificador, "## (%u) - Desalojado por fin de quantum", job->jid);
            planificador_cambiar_estado(job, ESTADO_READY);
            pthread_mutex_lock(&mutex_colas);
            list_add(cola_ready, job); // al final de la cola
            pthread_mutex_unlock(&mutex_colas);
            sem_post(&sem_hay_ready);
        }
        else{
            planificador_finalizar_job(job, "MOTIVO_DESCONOCIDO");
        }

    }

    close(socket_core);
    return NULL;
}
