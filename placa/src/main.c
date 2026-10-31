#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/bitarray.h>
#include <commons/collections/list.h>
#include <commons/collections/dictionary.h>
#include <commons/string.h>
#include <utils/utils.h>

// ============================================================================
// ESTRUCTURAS ADMINISTRATIVAS
// ============================================================================
typedef struct {
    uint32_t nro_pagina;
    int32_t nro_marco;             // -1 si no se encuentra residente en RAM
    uint32_t bloque_offload;       // Bloque asignado en el archivo de Offload
    bool presencia;                // Bit de Presencia (P)
    bool uso;                      // Bit de Uso (U)
    bool modificado;               // Bit de Modificado (M)
    bool lockeada;                 // Protegida contra algoritmos de reemplazo
    struct timespec ultimo_acceso; // Marca de tiempo para el algoritmo LRU
} entrada_pagina_t;

typedef struct {
    uint32_t jid;
    char* path_script;
    t_list* paginas;               // Lista de entrada_pagina_t*
    uint32_t base_logica_libre;    // Control de direcciones lógicas asignadas
} job_t; t_job_placa;

typedef struct {
    int32_t jid_duenio;
    int32_t nro_pagina;
} marco_t;

// ============================================================================
// VARIABLES GLOBALES DE LA PLACA
// ============================================================================
t_log* logger_placa;
t_config* config_placa;
t_list* jobs_placa;
pthread_mutex_t mutex_jobs = PTHREAD_MUTEX_INITIALIZER;
char* path_instrucciones = NULL;

// Lee el archivo de pseudocódigo y guarda una instrucción por línea
static t_job_placa* cargar_job(uint32_t jid, const char* path_completo) {
    FILE* f = fopen(path_completo, "r");
    if (f == NULL) {
        log_error(logger_placa, "No se pudo abrir el script: %s", path_completo);
        return NULL;
    }

    t_job_placa* job = malloc(sizeof(t_job_placa));
    job->jid = jid;
    job->instrucciones = NULL;
    job->cantidad = 0;

    char* linea = NULL;
    size_t cap = 0;
    while (getline(&linea, &cap, f) != -1) {
        linea[strcspn(linea, "\r\n")] = '\0';
        if (linea[0] == '\0') continue; // ignora líneas vacías
        job->instrucciones = realloc(job->instrucciones, sizeof(char*) * (job->cantidad + 1));
        job->instrucciones[job->cantidad++] = strdup(linea);
    }
    free(linea);
    fclose(f);
    return job;
}

static void crear_job(int socket_cliente) {
    uint32_t jid = 0, tam_path = 0;
    if (recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t)) <= 0) return;
    if (recibir_paquete_seguro(socket_cliente, &tam_path, sizeof(uint32_t)) <= 0) return;

    char* path = malloc(tam_path + 1);
    if (recibir_paquete_seguro(socket_cliente, path, tam_path) <= 0) {
        free(path);
        return;
    }
    path[tam_path] = '\0';

    // Path absoluto (Job inicial): se usa tal cual.
    // Path relativo (INIT_JOB): se busca en PATH_INSTRUCCIONES.
    char path_completo[512];
    if (path[0] == '/') {
        snprintf(path_completo, sizeof(path_completo), "%s", path);
    } else {
        snprintf(path_completo, sizeof(path_completo), "%s/%s", path_instrucciones, path);
    }

    t_job_placa* job = cargar_job(jid, path_completo);
    uint32_t ack = 0;
    if (job != NULL) {
        pthread_mutex_lock(&mutex_jobs);
        list_add(jobs_placa, job);
        pthread_mutex_unlock(&mutex_jobs);
        log_info(logger_placa, "## JID: %u - Job Creado", jid);
        ack = 1;
    }
    free(path);
    enviar_paquete_seguro(socket_cliente, &ack, sizeof(uint32_t));
}

static void fetch_instruccion(int socket_cliente) {
    uint32_t jid = 0, pc = 0;
    if (recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t)) <= 0) return;
    if (recibir_paquete_seguro(socket_cliente, &pc, sizeof(uint32_t)) <= 0) return;

    char* instruccion = NULL;
    pthread_mutex_lock(&mutex_jobs);
    for (int i = 0; i < list_size(jobs_placa); i++) {
        t_job_placa* j = list_get(jobs_placa, i);
        if (j->jid == jid && pc < (uint32_t) j->cantidad) {
            instruccion = strdup(j->instrucciones[pc]);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_jobs);

    if (instruccion == NULL) {
        log_error(logger_placa, "## JID: %u - No existe la instrucción %u, se responde EXIT", jid, pc);
        instruccion = strdup("EXIT");
    }

    log_info(logger_placa, "## JID: %u - Obtener instrucción: %u - Instrucción: %s", jid, pc, instruccion);

    uint32_t tam = strlen(instruccion);
    enviar_paquete_seguro(socket_cliente, &tam, sizeof(uint32_t));
    enviar_paquete_seguro(socket_cliente, instruccion, tam);
    free(instruccion);
}

void* memoria_usuario;
marco_t* tabla_marcos;
uint32_t cantidad_marcos;
uint32_t tamanio_pagina;
uint32_t retardo_memoria;
uint32_t retardo_offload;
char* algoritmo_reemplazo;

FILE* archivo_offload;
t_bitarray* bitmap_offload;
void* buffer_bitmap_offload;
uint32_t cantidad_bloques_offload;

t_dictionary* jobs_registrados;

pthread_mutex_t mutex_memoria = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_offload = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_jobs = PTHREAD_MUTEX_INITIALIZER;

static int socket_servidor = -1;
static uint32_t puntero_clock = 0;

// ============================================================================
// FUNCIONES AUXILIARES Y GESTIÓN DE RECURSOS
// ============================================================================
void liberar_recursos(int numero_senial) {
    log_info(logger_placa, "## Cerrando Placa y liberando recursos...");
    if (socket_servidor >= 0) close(socket_servidor);
    if (archivo_offload) fclose(archivo_offload);
    if (bitmap_offload) bitarray_destroy(bitmap_offload);
    if (buffer_bitmap_offload) free(buffer_bitmap_offload);
    if (memoria_usuario) free(memoria_usuario);
    if (tabla_marcos) free(tabla_marcos);
    if (jobs_registrados) dictionary_destroy_and_destroy_elements(jobs_registrados, free);
    if (config_placa) config_destroy(config_placa);
    if (logger_placa) log_destroy(logger_placa);
    exit(EXIT_SUCCESS);
}

int32_t reservar_bloque_offload() {
    pthread_mutex_lock(&mutex_offload);
    for (uint32_t indice_bloque = 0; indice_bloque < cantidad_bloques_offload; indice_bloque++) {
        if (!bitarray_test_bit(bitmap_offload, indice_bloque)) {
            bitarray_set_bit(bitmap_offload, indice_bloque);
            pthread_mutex_unlock(&mutex_offload);
            return indice_bloque;
        }
    }
    pthread_mutex_unlock(&mutex_offload);
    return -1;
}

void liberar_bloque_offload(uint32_t numero_bloque) {
    pthread_mutex_lock(&mutex_offload);
    bitarray_clean_bit(bitmap_offload, numero_bloque);
    pthread_mutex_unlock(&mutex_offload);
}

entrada_pagina_t* buscar_pagina(job_t* job_objetivo, uint32_t numero_pagina_buscada) {
    for (int indice_lista = 0; indice_lista < list_size(job_objetivo->paginas); indice_lista++) {
        entrada_pagina_t* pagina_actual = list_get(job_objetivo->paginas, indice_lista);
        if (pagina_actual->nro_pagina == numero_pagina_buscada) {
            return pagina_actual;
        }
    }
    return NULL;
}

void leer_de_offload(uint32_t numero_bloque, void* buffer_destino) {
    pthread_mutex_lock(&mutex_offload);
    usleep(retardo_offload * 1000);
    fseek(archivo_offload, numero_bloque * tamanio_pagina, SEEK_SET);
    fread(buffer_destino, tamanio_pagina, 1, archivo_offload);
    pthread_mutex_unlock(&mutex_offload);
}

void escribir_en_offload(uint32_t numero_bloque, void* buffer_origen) {
    pthread_mutex_lock(&mutex_offload);
    usleep(retardo_offload * 1000);
    fseek(archivo_offload, numero_bloque * tamanio_pagina, SEEK_SET);
    fwrite(buffer_origen, tamanio_pagina, 1, archivo_offload);
    fflush(archivo_offload);
    pthread_mutex_unlock(&mutex_offload);
}

// ============================================================================
// ALGORITMOS DE REEMPLAZO GLOBAL (LRU & CLOCK-M)
// ============================================================================
int32_t seleccionar_victima() {
    if (strcmp(algoritmo_reemplazo, "LRU") == 0) {
        int32_t marco_victima = -1;
        struct timespec tiempo_mas_antiguo = { .tv_sec = 0x7FFFFFFF, .tv_nsec = 0x7FFFFFFF };

        for (uint32_t indice_marco = 0; indice_marco < cantidad_marcos; indice_marco++) {
            if (tabla_marcos[indice_marco].jid_duenio != -1) {
                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%d", tabla_marcos[indice_marco].jid_duenio);
                job_t* job_evaluado = dictionary_get(jobs_registrados, clave_jid);
                entrada_pagina_t* pagina_evaluada = buscar_pagina(job_evaluado, tabla_marcos[indice_marco].nro_pagina);

                if (pagina_evaluada && !pagina_evaluada->lockeada) {
                    if (pagina_evaluada->ultimo_acceso.tv_sec < tiempo_mas_antiguo.tv_sec ||
                       (pagina_evaluada->ultimo_acceso.tv_sec == tiempo_mas_antiguo.tv_sec &&
                        pagina_evaluada->ultimo_acceso.tv_nsec < tiempo_mas_antiguo.tv_nsec)) {
                        tiempo_mas_antiguo = pagina_evaluada->ultimo_acceso;
                        marco_victima = indice_marco;
                    }
                }
            }
        }
        return marco_victima;
    }

    // Algoritmo CLOCK Modificado (CLOCK-M)
    while (1) {
        // Pasada 1: Buscar (U=0, M=0) ignorando páginas lockeadas
        for (uint32_t contador_recorrido = 0; contador_recorrido < cantidad_marcos; contador_recorrido++) {
            uint32_t posicion_actual = (puntero_clock + contador_recorrido) % cantidad_marcos;
            if (tabla_marcos[posicion_actual].jid_duenio != -1) {
                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%d", tabla_marcos[posicion_actual].jid_duenio);
                job_t* job_evaluado = dictionary_get(jobs_registrados, clave_jid);
                entrada_pagina_t* pagina_evaluada = buscar_pagina(job_evaluado, tabla_marcos[posicion_actual].nro_pagina);

                if (pagina_evaluada && !pagina_evaluada->lockeada && !pagina_evaluada->uso && !pagina_evaluada->modificado) {
                    puntero_clock = (posicion_actual + 1) % cantidad_marcos;
                    return posicion_actual;
                }
            }
        }

        // Pasada 2: Buscar (U=0, M=1) y bajar el bit U a false en el trayecto
        for (uint32_t contador_recorrido = 0; contador_recorrido < cantidad_marcos; contador_recorrido++) {
            uint32_t posicion_actual = (puntero_clock + contador_recorrido) % cantidad_marcos;
            if (tabla_marcos[posicion_actual].jid_duenio != -1) {
                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%d", tabla_marcos[posicion_actual].jid_duenio);
                job_t* job_evaluado = dictionary_get(jobs_registrados, clave_jid);
                entrada_pagina_t* pagina_evaluada = buscar_pagina(job_evaluado, tabla_marcos[posicion_actual].nro_pagina);

                if (pagina_evaluada && !pagina_evaluada->lockeada) {
                    if (!pagina_evaluada->uso && pagina_evaluada->modificado) {
                        puntero_clock = (posicion_actual + 1) % cantidad_marcos;
                        return posicion_actual;
                    }
                    pagina_evaluada->uso = false;
                }
            }
        }
    }
    return -1;
}

int32_t cargar_pagina_a_memoria(uint32_t jid_solicitante, uint32_t numero_pagina) {
    char clave_jid[16];
    snprintf(clave_jid, sizeof(clave_jid), "%u", jid_solicitante);
    job_t* job_solicitante = dictionary_get(jobs_registrados, clave_jid);
    entrada_pagina_t* pagina_solicitada = buscar_pagina(job_solicitante, numero_pagina);

    pthread_mutex_lock(&mutex_memoria);

    // 1. Intentar asignar un marco libre en la RAM de usuario
    int32_t marco_asignado = -1;
    for (uint32_t indice_marco = 0; indice_marco < cantidad_marcos; indice_marco++) {
        if (tabla_marcos[indice_marco].jid_duenio == -1) {
            marco_asignado = indice_marco;
            break;
        }
    }

    // 2. Si no hay marcos libres, ejecutar el algoritmo de reemplazo global
    if (marco_asignado == -1) {
        marco_asignado = seleccionar_victima();
        if (marco_asignado == -1) {
            pthread_mutex_unlock(&mutex_memoria);
            return -1; // Fallo: Todos los marcos de la memoria están lockeados
        }

        uint32_t jid_victima = tabla_marcos[marco_asignado].jid_duenio;
        uint32_t pagina_victima_nro = tabla_marcos[marco_asignado].nro_pagina;

        char clave_victima[16];
        snprintf(clave_victima, sizeof(clave_victima), "%u", jid_victima);
        job_t* job_victima = dictionary_get(jobs_registrados, clave_victima);
        entrada_pagina_t* pagina_victima = buscar_pagina(job_victima, pagina_victima_nro);

        log_info(logger_placa, "## Reemplazo - Marco: %d - JID Víctima: %u - Página Víctima: %u",
                 marco_asignado, jid_victima, pagina_victima_nro);

        // Si la página fue modificada, realizar el Writeback hacia el Offload
        if (pagina_victima->modificado) {
            escribir_en_offload(pagina_victima->bloque_offload, memoria_usuario + (marco_asignado * tamanio_pagina));
            log_info(logger_placa, "## JID: %u - Bajada al Offload - Página: %u", jid_victima, pagina_victima_nro);
            pagina_victima->modificado = false;
        }

        pagina_victima->presencia = false;
        pagina_victima->nro_marco = -1;
    }

    // 3. Traer la página desde el Offload hacia el marco seleccionado en la RAM
    leer_de_offload(pagina_solicitada->bloque_offload, memoria_usuario + (marco_asignado * tamanio_pagina));
    tabla_marcos[marco_asignado].jid_duenio = jid_solicitante;
    tabla_marcos[marco_asignado].nro_pagina = numero_pagina;

    pagina_solicitada->presencia = true;
    pagina_solicitada->nro_marco = marco_asignado;
    pagina_solicitada->uso = true;
    clock_gettime(CLOCK_MONOTONIC, &pagina_solicitada->ultimo_acceso);

    log_info(logger_placa, "## JID: %u - Subida a Memoria - Página: %u - Marco: %d",
             jid_solicitante, numero_pagina, marco_asignado);

    pthread_mutex_unlock(&mutex_memoria);
    return marco_asignado;
}

// ============================================================================
// CONSOLA INTERACTIVA LOCAL (stdin)
// ============================================================================
void* atender_consola_local(void* argumento_inutil) {
    char buffer_entrada[128];
    while (fgets(buffer_entrada, sizeof(buffer_entrada), stdin) != NULL) {
        buffer_entrada[strcspn(buffer_entrada, "\r\n")] = 0;

        if (strcmp(buffer_entrada, "INFO") == 0) {
            pthread_mutex_lock(&mutex_memoria);
            pthread_mutex_lock(&mutex_offload);
            pthread_mutex_lock(&mutex_jobs);

            uint32_t frames_libres = 0;
            uint32_t frames_lockeados = 0;

            for (uint32_t indice_marco = 0; indice_marco < cantidad_marcos; indice_marco++) {
                if (tabla_marcos[indice_marco].jid_duenio == -1) {
                    frames_libres++;
                } else {
                    char clave_jid[16];
                    snprintf(clave_jid, sizeof(clave_jid), "%d", tabla_marcos[indice_marco].jid_duenio);
                    job_t* job_evaluado = dictionary_get(jobs_registrados, clave_jid);
                    entrada_pagina_t* pagina_evaluada = buscar_pagina(job_evaluado, tabla_marcos[indice_marco].nro_pagina);
                    if (pagina_evaluada && pagina_evaluada->lockeada) {
                        frames_lockeados++;
                    }
                }
            }

            uint32_t bloques_offload_ocupados = 0;
            for (uint32_t indice_bloque = 0; indice_bloque < cantidad_bloques_offload; indice_bloque++) {
                if (bitarray_test_bit(bitmap_offload, indice_bloque)) {
                    bloques_offload_ocupados++;
                }
            }

            printf("\nESTADO DE LA PLACA\n");
            printf("Memoria Ocupada: %.2f%%\n", ((float)(cantidad_marcos - frames_libres) / cantidad_marcos) * 100);
            printf("Offload Ocupado: %.2f%%\n", ((float)bloques_offload_ocupados / cantidad_bloques_offload) * 100);
            printf("Frames: Libres: %u | Lockeados: %u | Totales: %u\n", frames_libres, frames_lockeados, cantidad_marcos);
            printf("Jobs Actuales: %d\n\n", dictionary_size(jobs_registrados));

            pthread_mutex_unlock(&mutex_jobs);
            pthread_mutex_unlock(&mutex_offload);
            pthread_mutex_unlock(&mutex_memoria);

        } else if (strcmp(buffer_entrada, "TLS") == 0) {
            pthread_mutex_lock(&mutex_jobs);
            printf("\n--- JOBS REGISTRADOS ---\n");
            
            void listar_trabajos(char* clave_diccionario, void* valor_job) {
                job_t* job_actual = (job_t*)valor_job;
                uint32_t paginas_residentes = 0;
                for (int indice_pagina = 0; indice_pagina < list_size(job_actual->paginas); indice_pagina++) {
                    entrada_pagina_t* pagina_actual = list_get(job_actual->paginas, indice_pagina);
                    if (pagina_actual->presencia) {
                        paginas_residentes++;
                    }
                }
                printf("Job ID: %u | Páginas Residentes: %u | Páginas Totales: %d\n",
                       job_actual->jid, paginas_residentes, list_size(job_actual->paginas));
            }
            
            dictionary_iterator(jobs_registrados, listar_trabajos);
            printf("\n");
            pthread_mutex_unlock(&mutex_jobs);
        } else {
            printf("Comando desconocido. Disponibles: INFO, TLS\n");
        }
    }
    return NULL;
}

// ============================================================================
// SERVIDOR MULTIHILO PRINCIPAL
// ============================================================================
void* atender_cliente_placa(void* socket_cliente_ptr) {
    int socket_cliente = *(int*)socket_cliente_ptr;
    free(socket_cliente_ptr);

    uint32_t tamanio_nombre = 0;
    if (recibir_paquete_seguro(socket_cliente, &tamanio_nombre, sizeof(uint32_t)) <= 0) {
        close(socket_cliente);
        return NULL;
    }
    char* nombre_modulo = malloc(tamanio_nombre);
    recibir_paquete_seguro(socket_cliente, nombre_modulo, tamanio_nombre);
    log_info(logger_placa, "## Módulo: %s", nombre_modulo);
    free(nombre_modulo);

    codigo_operacion_e codigo_op;
    while (recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
        switch (codigo_op) {

            // 1. CREACIÓN DE JOB
            case ENVIAR_NUEVO_JOB: {
                uint32_t jid = 0;
                uint32_t tamanio_path = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &tamanio_path, sizeof(uint32_t));
                
                char* path_script = malloc(tamanio_path);
                recibir_paquete_seguro(socket_cliente, path_script, tamanio_path);

                job_t* nuevo_job = malloc(sizeof(job_t));
                nuevo_job->jid = jid;
                nuevo_job->path_script = path_script;
                nuevo_job->paginas = list_create();
                nuevo_job->base_logica_libre = 0;

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                dictionary_put(jobs_registrados, clave_jid, nuevo_job);
                pthread_mutex_unlock(&mutex_jobs);

                log_info(logger_placa, "## JID: %u - Job Creado", jid);
                int32_t confirmacion_operacion = 0;
                enviar_paquete_seguro(socket_cliente, &confirmacion_operacion, sizeof(int32_t));
                break;
            }

            // 2. FETCH DE INSTRUCCIÓN (Solicitud del Core)
            case PEDIR_INSTRUCCION_A_PLACA: {
                uint32_t jid = 0;
                uint32_t program_counter = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &program_counter, sizeof(uint32_t));

                usleep(retardo_memoria * 1000);

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);
                pthread_mutex_unlock(&mutex_jobs);

                char path_completo[256];
                snprintf(path_completo, sizeof(path_completo), "%s/%s",
                         config_get_string_value(config_placa, "PATH_INSTRUCCIONES"), job_encontrado->path_script);

                FILE* archivo_script = fopen(path_completo, "r");
                char* instruccion_obtenida = NULL;
                
                if (archivo_script) {
                    char* linea_buffer = NULL;
                    size_t longitud_linea = 0;
                    ssize_t bytes_leidos;
                    uint32_t linea_actual = 0;

                    while ((bytes_leidos = getline(&linea_buffer, &longitud_linea, archivo_script)) != -1) {
                        if (linea_actual == program_counter) {
                            linea_buffer[strcspn(linea_buffer, "\r\n")] = 0;
                            instruccion_obtenida = strdup(linea_buffer);
                            break;
                        }
                        linea_actual++;
                    }
                    free(linea_buffer);
                    fclose(archivo_script);
                }
                
                if (!instruccion_obtenida) {
                    instruccion_obtenida = strdup("EXIT");
                }

                log_info(logger_placa, "## JID: %u - Obtener instrucción: %u - Instrucción: %s",
                         jid, program_counter, instruccion_obtenida);
                
                uint32_t tamanio_instruccion = strlen(instruccion_obtenida) + 1;
                enviar_paquete_seguro(socket_cliente, &tamanio_instruccion, sizeof(uint32_t));
                enviar_paquete_seguro(socket_cliente, instruccion_obtenida, tamanio_instruccion);
                free(instruccion_obtenida);
                break;
            }

            // 3. TRADUCCIÓN / CONSULTA DE MARCO MMU
            case PEDIR_MARCO_A_PLACA: {
                uint32_t jid = 0;
                uint32_t numero_pagina = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &numero_pagina, sizeof(uint32_t));

                usleep(retardo_memoria * 1000);

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);
                entrada_pagina_t* pagina_buscada = buscar_pagina(job_encontrado, numero_pagina);
                pthread_mutex_unlock(&mutex_jobs);

                int32_t marco_respuesta = -1; // -1 indica Page Fault a la MMU del Core
                if (pagina_buscada && pagina_buscada->presencia) {
                    pagina_buscada->lockeada = true; // Se protege contra reemplazo durante la ráfaga
                    pagina_buscada->uso = true;
                    clock_gettime(CLOCK_MONOTONIC, &pagina_buscada->ultimo_acceso);
                    marco_respuesta = pagina_buscada->nro_marco;
                }
                enviar_paquete_seguro(socket_cliente, &marco_respuesta, sizeof(int32_t));
                break;
            }

            // 4. RESOLUCIÓN DE PAGE FAULT
            case ERROR_PAGE_FAULT: {
                uint32_t jid = 0;
                uint32_t numero_pagina = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &numero_pagina, sizeof(uint32_t));

                int32_t marco_cargado = cargar_pagina_a_memoria(jid, numero_pagina);
                enviar_paquete_seguro(socket_cliente, &marco_cargado, sizeof(int32_t));
                break;
            }

            // 5. ASIGNACIÓN DE ESPACIO (ALLOC)
            case SYSCALL_BLOQUEANTE: {
                uint32_t jid = 0;
                uint32_t tamanio_solicitado = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &tamanio_solicitado, sizeof(uint32_t));

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);

                uint32_t paginas_necesarias = (tamanio_solicitado + tamanio_pagina - 1) / tamanio_pagina;
                uint32_t direccion_logica_retorno = job_encontrado->base_logica_libre;
                bool espacio_suficiente = true;

                t_list* nuevas_paginas = list_create();
                for (uint32_t indice_pagina = 0; indice_pagina < paginas_necesarias; indice_pagina++) {
                    int32_t bloque_reservado = reservar_bloque_offload();
                    if (bloque_reservado == -1) {
                        espacio_suficiente = false;
                        break;
                    }
                    entrada_pagina_t* nueva_pagina = malloc(sizeof(entrada_pagina_t));
                    nueva_pagina->nro_pagina = (job_encontrado->base_logica_libre / tamanio_pagina) + indice_pagina;
                    nueva_pagina->nro_marco = -1;
                    nueva_pagina->bloque_offload = bloque_reservado;
                    nueva_pagina->presencia = false;
                    nueva_pagina->uso = false;
                    nueva_pagina->modificado = false;
                    nueva_pagina->lockeada = false;
                    list_add(nuevas_paginas, nueva_pagina);
                }

                if (espacio_suficiente) {
                    list_add_all(job_encontrado->paginas, nuevas_paginas);
                    list_destroy(nuevas_paginas);
                    job_encontrado->base_logica_libre += paginas_necesarias * tamanio_pagina;
                    log_info(logger_placa, "## JID: %u - Asignación - Dirección Lógica: %u - Tamaño: %u",
                             jid, direccion_logica_retorno, tamanio_solicitado);
                } else {
                    for (int indice_cancelacion = 0; indice_cancelacion < list_size(nuevas_paginas); indice_cancelacion++) {
                        entrada_pagina_t* pagina_cancelada = list_get(nuevas_paginas, indice_cancelacion);
                        liberar_bloque_offload(pagina_cancelada->bloque_offload);
                        free(pagina_cancelada);
                    }
                    list_destroy(nuevas_paginas);
                    direccion_logica_retorno = (uint32_t)-1;
                }
                pthread_mutex_unlock(&mutex_jobs);

                enviar_paquete_seguro(socket_cliente, &direccion_logica_retorno, sizeof(uint32_t));
                break;
            }

            // 6. LECTURA DE DATOS
            case LEER_DE_MEMORIA: {
                uint32_t jid = 0;
                uint32_t direccion_fisica = 0;
                uint32_t tamanio_lectura = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &direccion_fisica, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &tamanio_lectura, sizeof(uint32_t));

                usleep(retardo_memoria * 1000);

                void* buffer_lectura = malloc(tamanio_lectura);
                pthread_mutex_lock(&mutex_memoria);
                memcpy(buffer_lectura, memoria_usuario + direccion_fisica, tamanio_lectura);
                pthread_mutex_unlock(&mutex_memoria);

                log_info(logger_placa, "## JID: %u - Lectura - Dir. Física: %u - Tamaño: %u", jid, direccion_fisica, tamanio_lectura);
                enviar_paquete_seguro(socket_cliente, buffer_lectura, tamanio_lectura);
                free(buffer_lectura);
                break;
            }

            // 7. ESCRITURA DE DATOS
            case ESCRIBIR_EN_MEMORIA: {
                uint32_t jid = 0;
                uint32_t direccion_fisica = 0;
                uint32_t tamanio_escritura = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &direccion_fisica, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &tamanio_escritura, sizeof(uint32_t));

                void* buffer_escritura = malloc(tamanio_escritura);
                recibir_paquete_seguro(socket_cliente, buffer_escritura, tamanio_escritura);

                usleep(retardo_memoria * 1000);

                pthread_mutex_lock(&mutex_memoria);
                memcpy(memoria_usuario + direccion_fisica, buffer_escritura, tamanio_escritura);
                
                uint32_t numero_marco = direccion_fisica / tamanio_pagina;
                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);
                entrada_pagina_t* pagina_escrita = buscar_pagina(job_encontrado, tabla_marcos[numero_marco].nro_pagina);
                
                if (pagina_escrita) {
                    pagina_escrita->modificado = true;
                    pagina_escrita->uso = true;
                    clock_gettime(CLOCK_MONOTONIC, &pagina_escrita->ultimo_acceso);
                }
                pthread_mutex_unlock(&mutex_memoria);

                log_info(logger_placa, "## JID: %u - Escritura - Dir. Física: %u - Tamaño: %u", jid, direccion_fisica, tamanio_escritura);
                free(buffer_escritura);

                int32_t confirmacion_operacion = 0;
                enviar_paquete_seguro(socket_cliente, &confirmacion_operacion, sizeof(int32_t));
                break;
            }

            // 8. DESLOCKEO DE PÁGINAS
            case UNLOCK_PAGES: {
                uint32_t jid = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);
                if (job_encontrado) {
                    for (int indice_pagina = 0; indice_pagina < list_size(job_encontrado->paginas); indice_pagina++) {
                        entrada_pagina_t* pagina_actual = list_get(job_encontrado->paginas, indice_pagina);
                        pagina_actual->lockeada = false;
                    }
                }
                pthread_mutex_unlock(&mutex_jobs);

                int32_t confirmacion_operacion = 0;
                enviar_paquete_seguro(socket_cliente, &confirmacion_operacion, sizeof(int32_t));
                break;
            }

            // 9. LIBERACIÓN PARCIAL DE ESPACIO (FREE)
            case LIBERAR_ESPACIO: {
                uint32_t jid = 0;
                uint32_t direccion_logica = 0;
                uint32_t tamanio_liberar = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &direccion_logica, sizeof(uint32_t));
                recibir_paquete_seguro(socket_cliente, &tamanio_liberar, sizeof(uint32_t));

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_encontrado = dictionary_get(jobs_registrados, clave_jid);

                if (job_encontrado) {
                    uint32_t pagina_inicio = direccion_logica / tamanio_pagina;
                    uint32_t paginas_a_liberar = (tamanio_liberar + tamanio_pagina - 1) / tamanio_pagina;

                    pthread_mutex_lock(&mutex_memoria);
                    for (uint32_t indice_relativo = 0; indice_relativo < paginas_a_liberar; indice_relativo++) {
                        entrada_pagina_t* pagina_eliminar = buscar_pagina(job_encontrado, pagina_inicio + indice_relativo);
                        if (pagina_eliminar) {
                            if (pagina_eliminar->presencia) {
                                tabla_marcos[pagina_eliminar->nro_marco].jid_duenio = -1;
                                tabla_marcos[pagina_eliminar->nro_marco].nro_pagina = -1;
                            }
                            liberar_bloque_offload(pagina_eliminar->bloque_offload);
                            list_remove_element(job_encontrado->paginas, pagina_eliminar);
                            free(pagina_eliminar);
                        }
                    }
                    pthread_mutex_unlock(&mutex_memoria);

                    log_info(logger_placa, "## JID: %u - Liberación - Dirección Lógica: %u - Tamaño: %u",
                             jid, direccion_logica, tamanio_liberar);
                }
                pthread_mutex_unlock(&mutex_jobs);

                int32_t confirmacion_operacion = 0;
                enviar_paquete_seguro(socket_cliente, &confirmacion_operacion, sizeof(int32_t));
                break;
            }

            // 10. FINALIZACIÓN DE JOB
            case FIN_DE_QUANTUM:
            case LIBERAR_PAGINAS: {
                uint32_t jid = 0;
                recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t));

                char clave_jid[16];
                snprintf(clave_jid, sizeof(clave_jid), "%u", jid);
                pthread_mutex_lock(&mutex_jobs);
                job_t* job_destruir = dictionary_remove(jobs_registrados, clave_jid);
                pthread_mutex_unlock(&mutex_jobs);

                if (job_destruir) {
                    pthread_mutex_lock(&mutex_memoria);
                    for (int indice_pagina = 0; indice_pagina < list_size(job_destruir->paginas); indice_pagina++) {
                        entrada_pagina_t* pagina_actual = list_get(job_destruir->paginas, indice_pagina);
                        if (pagina_actual->presencia) {
                            tabla_marcos[pagina_actual->nro_marco].jid_duenio = -1;
                            tabla_marcos[pagina_actual->nro_marco].nro_pagina = -1;
                        }
                        liberar_bloque_offload(pagina_actual->bloque_offload);
                        free(pagina_actual);
                    }
                    pthread_mutex_unlock(&mutex_memoria);

                    list_destroy(job_destruir->paginas);
                    free(job_destruir->path_script);
                    free(job_destruir);
                }

                int32_t confirmacion_operacion = 0;
                enviar_paquete_seguro(socket_cliente, &confirmacion_operacion, sizeof(int32_t));
                break;
            }

            default:
                break;
        }
    }

    close(socket_cliente);
    return NULL;
}

// ============================================================================
// MAIN DE INICIALIZACIÓN
// ============================================================================
int main(int argc, char* argv[]) {
    signal(SIGINT, liberar_recursos);

    if (argc < 2) {
        printf("Uso: ./bin/placa [Archivo Config]\n");
        return EXIT_FAILURE;
    }

    logger_placa = log_create("placa.log", "PLACA", 1, LOG_LEVEL_INFO);
    config_placa = config_create(argv[1]);
    if (!config_placa) return EXIT_FAILURE;

    path_instrucciones = strdup(config_get_string_value(config_placa, "PATH_INSTRUCCIONES"));
    jobs_placa = list_create();

    char* puerto_escucha = config_get_string_value(config_placa, "PUERTO_ESCUCHA");
    uint32_t tamanio_memoria = config_get_int_value(config_placa, "TAM_MEMORIA");
    tamanio_pagina = config_get_int_value(config_placa, "TAM_PAGINA");
    retardo_memoria = config_get_int_value(config_placa, "RETARDO_MEMORIA");
    retardo_offload = config_get_int_value(config_placa, "RETARDO_OFFLOAD");
    algoritmo_reemplazo = config_get_string_value(config_placa, "ALGORITMO_REEMPLAZO");
    char* path_offload = config_get_string_value(config_placa, "PATH_OFFLOAD");
    uint32_t tamanio_offload = config_get_int_value(config_placa, "TAM_OFFLOAD");

    // 1. Inicialización de Memoria RAM de Usuario
    memoria_usuario = calloc(1, tamanio_memoria);
    cantidad_marcos = tamanio_memoria / tamanio_pagina;
    tabla_marcos = malloc(sizeof(marco_t) * cantidad_marcos);
    for (uint32_t indice_marco = 0; indice_marco < cantidad_marcos; indice_marco++) {
        tabla_marcos[indice_marco].jid_duenio = -1;
        tabla_marcos[indice_marco].nro_pagina = -1;
    }

    // 2. Inicialización de Archivo de Offload (Swap)
    cantidad_bloques_offload = tamanio_offload / tamanio_pagina;
    archivo_offload = fopen(path_offload, "wb+");
    ftruncate(fileno(archivo_offload), tamanio_offload);

    uint32_t bytes_bitmap_offload = (cantidad_bloques_offload + 7) / 8;
    buffer_bitmap_offload = calloc(1, bytes_bitmap_offload);
    bitmap_offload = bitarray_create_with_mode(buffer_bitmap_offload, bytes_bitmap_offload, LSB_FIRST);

    jobs_registrados = dictionary_create();

    // 3. Hilo de Consola Interactiva Local por stdin
    pthread_t hilo_consola;
    pthread_create(&hilo_consola, NULL, atender_consola_local, NULL);
    pthread_detach(hilo_consola);

    // 4. Servidor Multihilo Principal
    socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_placa, "Placa escuchando en puerto %s...", puerto_escucha);

    while (1) {
        int* socket_cliente_ptr = malloc(sizeof(int));
        *socket_cliente_ptr = accept(socket_servidor, NULL, NULL);
        if (*socket_cliente_ptr < 0) {
            free(socket_cliente_ptr);
            continue;
        }
        pthread_t hilo_cliente;
        pthread_create(&hilo_cliente, NULL, atender_cliente_placa, socket_cliente_ptr);
        pthread_detach(hilo_cliente);
    }

    liberar_recursos(0);
    return EXIT_SUCCESS;
}