#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include "planificador.h"

algoritmo_e g_algoritmo;
int g_rr_quantum;
int g_grado_multiprogramacion;
uint32_t g_proximo_jid = 0;
double g_estimacion_inicial;
double g_HRRN_alpha;
char* g_path_datos;
int g_retardo_loader;
char* g_path_reportes;

t_list* cola_new;
t_list* cola_ready;
t_list* jobs_exec;
t_list* jobs_todos;
t_list* jobs_block;

pthread_mutex_t mutex_colas;
pthread_mutex_t mutex_placa;
pthread_mutex_t mutex_storage;
sem_t sem_hay_ready;
sem_t sem_hay_cupo_multiprog;
sem_t sem_hay_new;

static algoritmo_e parsear_algoritmo(char* str) {
    if (strcmp(str, "FIFO") == 0) return ALGO_FIFO;
    if (strcmp(str, "RR") == 0) return ALGO_RR;
    if (strcmp(str, "HRRN") == 0) return ALGO_HRRN;
    return ALGO_FIFO;
}

void planificador_inicializar(t_config* config) {
    cola_new = list_create();
    cola_ready = list_create();
    jobs_exec = list_create();
    jobs_todos = list_create();
    jobs_block = list_create();

    pthread_mutex_init(&mutex_colas, NULL);
    pthread_mutex_init(&mutex_placa, NULL);
    pthread_mutex_init(&mutex_storage, NULL);
    sem_init(&sem_hay_ready, 0, 0);
    sem_init(&sem_hay_new, 0, 0);

    g_algoritmo = parsear_algoritmo(config_get_string_value(config, "ALGORITMO_PLANIFICACION"));
    g_rr_quantum = config_get_int_value(config, "RR_QUANTUM");
    g_grado_multiprogramacion = config_get_int_value(config, "GRADO_MULTIPROGRAMACION");
    g_estimacion_inicial = config_get_double_value(config, "ESTIMACION_INICIAL");
    g_HRRN_alpha = config_get_double_value(config, "HRRN_ALFA");
    g_path_datos = config_get_string_value(config, "PATH_DATOS");
    g_retardo_loader = config_get_int_value(config, "RETARDO_LOADER");
    g_path_reportes = config_get_string_value(config, "PATH_REPORTES");

    sem_init(&sem_hay_cupo_multiprog, 0, g_grado_multiprogramacion);
}

t_job* planificador_buscar_job(uint32_t jid) {
    pthread_mutex_lock(&mutex_colas);
    t_job* encontrado = NULL;
    for (int i = 0; i < list_size(jobs_todos); i++) {
        t_job* j = list_get(jobs_todos, i);
        if (j->jid == jid) { encontrado = j; break; }
    }
    pthread_mutex_unlock(&mutex_colas);
    return encontrado;
}

uint32_t planificador_agregar_job_new(char* path_pseudocodigo) {
    pthread_mutex_lock(&mutex_colas);
    uint32_t jid = g_proximo_jid++;
    t_job* job = job_crear(jid, path_pseudocodigo);
    list_add(cola_new, job);
    job->ingreso_a_new = obtener_tiempo_actual();
    list_add(jobs_todos, job);
    pthread_mutex_unlock(&mutex_colas);

    log_info(logger_planificador, "## (%u) Se crea el Job - Estado: NEW", jid);
    sem_post(&sem_hay_new);
    return jid;
}

void planificador_cambiar_estado(t_job* job, estado_job_e nuevo_estado) {
    estado_job_e anterior = job->estado;
    job->estado = nuevo_estado;
    if(anterior == ESTADO_NEW && nuevo_estado == ESTADO_READY) {
        job->tiempo_de_espera_en_new = obtener_tiempo_actual() - job->ingreso_a_new;
    }
    if(anterior == ESTADO_READY && nuevo_estado != ESTADO_READY){
        job->tiempo_de_espera = obtener_tiempo_actual() - job->tiempo_de_ingreso_ready;
        job->tiempo_total_en_ready += job->tiempo_de_espera;
    }
    if (nuevo_estado == ESTADO_READY){
        job->tiempo_de_ingreso_ready = obtener_tiempo_actual();
    }
    if (nuevo_estado == ESTADO_EXEC && anterior != ESTADO_EXEC) {
        job->cant_ready_a_exec++;
        job->tiempo_de_ingreso_exec = obtener_tiempo_actual();
    }
    if (nuevo_estado == ESTADO_READY && anterior == ESTADO_EXEC){
        job->ultimo_tiempo_real_de_ejecucion = obtener_tiempo_actual() - job->tiempo_de_ingreso_exec;
    }
    if(nuevo_estado == ESTADO_EXEC && anterior != ESTADO_EXEC){
        job->tiempo_de_ingreso_exec = obtener_tiempo_actual();
    }
    if(nuevo_estado != ESTADO_EXEC && anterior == ESTADO_EXEC){
        double tiempo_de_exec = obtener_tiempo_actual() - job->tiempo_de_ingreso_exec;
        job->tiempo_total_de_ejecucion += tiempo_de_exec;
    }

    log_info(logger_planificador, "## (%u) Pasa del estado %s al estado %s",
             job->jid, estado_to_string(anterior), estado_to_string(nuevo_estado));
    
}

// ---------- LARGO PLAZO ----------
static void placa_crear_job(t_job* job) {
    if (fd_conexion_placa < 0) return;

    codigo_operacion_e operacion = ENVIAR_NUEVO_JOB;
    uint32_t tam_path = strlen(job->path_pseudocodigo) + 1;
    uint32_t ack = 0;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &job->jid, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, &tam_path, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, job->path_pseudocodigo, tam_path);
    recibir_paquete_seguro(fd_conexion_placa, &ack, sizeof(uint32_t)); 
    pthread_mutex_unlock(&mutex_placa);
}

uint32_t placa_asignar_espacio(uint32_t jid, uint32_t tamanio){
    if(fd_conexion_placa < 0) return RESPUESTA_ERROR_PLACA;

    codigo_operacion_e operacion = SYSCALL_BLOQUEANTE;
    uint32_t direccion_logica = RESPUESTA_ERROR_PLACA;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, &tamanio, sizeof(uint32_t));
    if(recibir_paquete_seguro(fd_conexion_placa, &direccion_logica, sizeof(uint32_t)) <= 0)
        direccion_logica = RESPUESTA_ERROR_PLACA;
    pthread_mutex_unlock(&mutex_placa);

    return direccion_logica;
}

uint32_t placa_liberar_espacio(uint32_t jid, uint32_t direccion_logica, uint32_t tamanio_liberar){
    if(fd_conexion_placa < 0) return -1;

    codigo_operacion_e operacion = LIBERAR_ESPACIO;
    uint32_t confirmacion = -1;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, &direccion_logica, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, &tamanio_liberar, sizeof(uint32_t));
    if(recibir_paquete_seguro(fd_conexion_placa, &confirmacion, sizeof(uint32_t)) <= 0)
        confirmacion = -1;
    pthread_mutex_unlock(&mutex_placa);

    return (confirmacion == 0) ? 1 : -1;
}

void placa_deslockear_paginas(uint32_t jid){
    if(fd_conexion_placa < 0) return;

    codigo_operacion_e operacion = UNLOCK_PAGES;
    uint32_t ack = 0;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
    recibir_paquete_seguro(fd_conexion_placa, &ack, sizeof(uint32_t));
    pthread_mutex_unlock(&mutex_placa);

    log_info(logger_planificador, "## (%u) - Deslockeo de páginas", jid);
}

void placa_finalizar_job(uint32_t jid){
    if(fd_conexion_placa < 0) return;

    codigo_operacion_e operacion = LIBERAR_PAGINAS;
    uint32_t ack = 0;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
    recibir_paquete_seguro(fd_conexion_placa, &ack, sizeof(uint32_t));
    pthread_mutex_unlock(&mutex_placa);
}

void* placa_leer_memoria(uint32_t jid, uint32_t direccion_fisica, uint32_t tamanio){
        if(fd_conexion_placa < 0) return NULL;

        codigo_operacion_e operacion = LEER_DE_MEMORIA;
        void* contenido = malloc(tamanio);

        pthread_mutex_lock(&mutex_placa);
        enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
        enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, &direccion_fisica, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, &tamanio, sizeof(uint32_t));
        int resultado = recibir_paquete_seguro(fd_conexion_placa, contenido, tamanio);
        pthread_mutex_unlock(&mutex_placa);

        if(resultado <= 0){
            free(contenido);
            return NULL;
        }

        log_info(logger_planificador, "## (%u) - Lectura - Dirección Física: %u - Tamaño: %u",
                    jid, direccion_fisica, tamanio);

        return contenido;
}

int placa_escribir_memoria(uint32_t jid, uint32_t direccion_fisica, void* contenido, uint32_t tamanio){
        if(fd_conexion_placa < 0) return -1;

        codigo_operacion_e operacion = ESCRIBIR_EN_MEMORIA;
        uint32_t ack = 0;

        pthread_mutex_lock(&mutex_placa);
        enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
        enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, &direccion_fisica, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, &tamanio, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, contenido, tamanio);
        int resultado = recibir_paquete_seguro(fd_conexion_placa, &ack, sizeof(uint32_t));
        pthread_mutex_unlock(&mutex_placa);

        if(resultado <= 0) return -1;

        log_info(logger_planificador, "## (%u) - Escritura - Dirección Física: %u - Tamaño: %u",
                    jid, direccion_fisica, tamanio);

        return 1;
}

uint32_t placa_cargar_pagina(uint32_t jid, uint32_t nro_pagina) {
    if (fd_conexion_placa < 0) return RESPUESTA_ERROR_PLACA;

    codigo_operacion_e operacion = ERROR_PAGE_FAULT;
    uint32_t marco = RESPUESTA_ERROR_PLACA;

    pthread_mutex_lock(&mutex_placa);
    enviar_paquete_seguro(fd_conexion_placa, &operacion, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_placa, &jid, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, &nro_pagina, sizeof(uint32_t));
    if (recibir_paquete_seguro(fd_conexion_placa, &marco, sizeof(uint32_t)) <= 0) 
        marco = RESPUESTA_ERROR_PLACA;

    pthread_mutex_unlock(&mutex_placa);

    return marco;
}

void* hilo_largo_plazo(void* arg) {
    while (1) {
        sem_wait(&sem_hay_new);
        sem_wait(&sem_hay_cupo_multiprog); 

        pthread_mutex_lock(&mutex_colas);
        t_job* job = list_remove(cola_new, 0);
        pthread_mutex_unlock(&mutex_colas);
        placa_crear_job(job);
        pthread_mutex_lock(&mutex_colas);
        planificador_cambiar_estado(job, ESTADO_READY);
        list_add(cola_ready, job);
        pthread_mutex_unlock(&mutex_colas);

        sem_post(&sem_hay_ready);
    }
    return NULL;
}

// ---------- CORTO PLAZO ----------

static void calcular_prioridad_debug(t_job* job){
    double espera = obtener_tiempo_actual() - job->tiempo_de_ingreso_ready;
    double estimacion = job->estimacion_proxima_rafaga;
    if(estimacion > 0.0)
    job->prioridad = (espera + estimacion) / estimacion;
    log_info(logger_planificador, "## (%u) - Prioridad HRRN calculada: %.2f - Estimación próxima ráfaga: %.2f", 
         job->jid, job->prioridad, job->estimacion_proxima_rafaga);
}

static void calcular_prioridades_ready(t_list* lista) {
    for (int i = 0; i < list_size(lista); i++) {
        t_job* job = list_get(lista, i);
        calcular_prioridad_debug(job); // actualiza job->prioridad y loguea
    }
}

static bool comparador_prioridad(void* a, void* b) {
    return ((t_job*)a)->prioridad > ((t_job*)b)->prioridad;
}

static t_job* extraer_proximo_job() {
    pthread_mutex_lock(&mutex_colas);
    t_job* job = NULL;
    
    if (list_size(cola_ready) > 0) {
        if(g_algoritmo == ALGO_HRRN){
            calcular_prioridades_ready(cola_ready);
            list_sort(cola_ready, comparador_prioridad);
        }
        // Para FIFO y RR alcanza con FIFO puro sobre la cola
        job = list_remove(cola_ready, 0);
    }
    pthread_mutex_unlock(&mutex_colas);
    return job;
}


static bool core_conectado(int socket_core) {
    char byte;
    // Espía el socket sin consumir datos y sin bloquearse
    ssize_t n = recv(socket_core, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
    if (n == 0) return false;   // el Core cerró la conexión
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    return true;
}

t_job* planificador_obtener_siguiente_job(int socket_core) {
    sem_wait(&sem_hay_ready);
    if (!core_conectado(socket_core)) {
        sem_post(&sem_hay_ready);   // el Job queda para otro Core
        return NULL;
    }
    return extraer_proximo_job();
}

void planificador_bloquear_job(t_job* job){
    pthread_mutex_lock(&mutex_colas);
    planificador_cambiar_estado(job, ESTADO_BLOCK);
    list_add(jobs_block, job);
    pthread_mutex_unlock(&mutex_colas);
}

void planificador_desbloquear_job(t_job* job){
    pthread_mutex_lock(&mutex_colas);
    list_remove_element(jobs_block, job);
    planificador_cambiar_estado(job, ESTADO_READY);
    list_add(cola_ready, job);
    pthread_mutex_unlock(&mutex_colas);
    sem_post(&sem_hay_ready);
    }

void planificador_finalizar_job(t_job* job, const char* motivo) {
    pthread_mutex_lock(&mutex_colas);
    list_remove_element(jobs_exec, job);
    list_remove_element(jobs_block, job);
    planificador_cambiar_estado(job, ESTADO_EXIT);
    pthread_mutex_unlock(&mutex_colas);

    placa_finalizar_job(job->jid);

    double tiempo_total_desde_inicio = obtener_tiempo_actual() - job->ingreso_a_new;

    log_info(logger_planificador,
        "## (%u) finalizó su ejecución con motivo de %s. Estadísticas: "
        "Tiempo total de ejecución=%.2f, Tiempo acumulado de espera=%.2f, Tiempo acumulado para ingresar=%.2f, Memoria dinámica máxima=%u, syscalls=%u, page_faults=%u, ready_a_exec=%u ",
        job->jid, motivo, tiempo_total_desde_inicio, job->tiempo_total_en_ready, job->tiempo_de_espera_en_new, job->memoria_dinamica_maxima,job->cant_syscalls, job->cant_page_faults, job->cant_ready_a_exec);

    pthread_mutex_lock(&mutex_colas);
    list_remove_element(jobs_todos, job);
    pthread_mutex_unlock(&mutex_colas);
    job_destruir(job);

    sem_post(&sem_hay_cupo_multiprog); 
}

int storage_guardar_checkpoint(char* nombre, void* datos, uint32_t tamanio) {
    if (fd_conexion_storage < 0 || nombre == NULL) return -1;

    codigo_operacion_e op = GUARDAR_CHECKPOINT;
    char nombre_fijo[23];
    memset(nombre_fijo, 0, sizeof(nombre_fijo));
    strncpy(nombre_fijo, nombre, sizeof(nombre_fijo) - 1);
    uint32_t respuesta = 1;

    pthread_mutex_lock(&mutex_storage);
    enviar_paquete_seguro(fd_conexion_storage, &op, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_storage, nombre_fijo, sizeof(nombre_fijo));
    enviar_paquete_seguro(fd_conexion_storage, &tamanio, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_storage, datos, tamanio);

    if (recibir_paquete_seguro(fd_conexion_storage, &respuesta, sizeof(uint32_t)) <= 0) {
        respuesta = 1;
    }
    pthread_mutex_unlock(&mutex_storage);

    return (respuesta == 0) ? 1 : -1;
}

void* storage_cargar_checkpoint(char* nombre, uint32_t tamanio_esperado) {
    if (fd_conexion_storage < 0 || nombre == NULL) return NULL;

    codigo_operacion_e op = CARGAR_CHECKPOINT;
    char nombre_fijo[23];
    memset(nombre_fijo, 0, sizeof(nombre_fijo));
    strncpy(nombre_fijo, nombre, sizeof(nombre_fijo) - 1);
    uint32_t respuesta = 1;

    pthread_mutex_lock(&mutex_storage);
    enviar_paquete_seguro(fd_conexion_storage, &op, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_storage, nombre_fijo, sizeof(nombre_fijo));

    int bytes_recibidos = recibir_paquete_seguro(fd_conexion_storage, &respuesta, sizeof(uint32_t));

    if (bytes_recibidos <= 0 || respuesta != 0) {
        pthread_mutex_unlock(&mutex_storage);
        return NULL;
    }

    uint32_t tamanio_real = 0;
    if (recibir_paquete_seguro(fd_conexion_storage, &tamanio_real, sizeof(uint32_t)) <= 0) {
        pthread_mutex_unlock(&mutex_storage);
        return NULL;
    }

    void* buffer = malloc(tamanio_real);
    if (recibir_paquete_seguro(fd_conexion_storage, buffer, tamanio_real) <= 0) {
        free(buffer);
        pthread_mutex_unlock(&mutex_storage);
        return NULL;
    }
    pthread_mutex_unlock(&mutex_storage);

    if(tamanio_real < tamanio_esperado){
        free(buffer);
        return NULL;
    }

    return buffer;
}

int storage_eliminar_checkpoint(char* nombre) {
    if (fd_conexion_storage < 0 || nombre == NULL) return -1;

    codigo_operacion_e op = ELIMINAR_CHECKPOINT;
    char nombre_fijo[23];
    memset(nombre_fijo, 0, sizeof(nombre_fijo));
    strncpy(nombre_fijo, nombre, sizeof(nombre_fijo) - 1);
    uint32_t respuesta = 1;

    pthread_mutex_lock(&mutex_storage);
    enviar_paquete_seguro(fd_conexion_storage, &op, sizeof(codigo_operacion_e));
    enviar_paquete_seguro(fd_conexion_storage, nombre_fijo, sizeof(nombre_fijo));

    recibir_paquete_seguro(fd_conexion_storage, &respuesta, sizeof(uint32_t));
    pthread_mutex_unlock(&mutex_storage);

    return (int)respuesta;
}