#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "planificador.h"

algoritmo_e g_algoritmo;
int g_rr_quantum;
int g_grado_multiprogramacion;
uint32_t g_proximo_jid = 0;
double g_estimacion_inicial;
double g_HRRN_alpha;

t_list* cola_new;
t_list* cola_ready;
t_list* jobs_exec;
t_list* jobs_todos;

pthread_mutex_t mutex_colas;
pthread_mutex_t mutex_placa;
sem_t sem_hay_ready;
sem_t sem_hay_cupo_multiprog;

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

    pthread_mutex_init(&mutex_colas, NULL);
    pthread_mutex_init(&mutex_placa, NULL);
    sem_init(&sem_hay_ready, 0, 0);

    g_algoritmo = parsear_algoritmo(config_get_string_value(config, "ALGORITMO_PLANIFICACION"));
    g_rr_quantum = config_get_int_value(config, "RR_QUANTUM");
    g_grado_multiprogramacion = config_get_int_value(config, "GRADO_MULTIPROGRAMACION");
    g_estimacion_inicial = config_get_double_value(config, "ESTIMACION_INICIAL");
    g_HRRN_alpha = config_get_double_value(config, "HRRN_ALFA");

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

void* hilo_largo_plazo(void* arg) {
    while (1) {
        sem_wait(&sem_hay_cupo_multiprog); 

        pthread_mutex_lock(&mutex_colas);
        while (list_size(cola_new) == 0) {
            pthread_mutex_unlock(&mutex_colas);
            usleep(50000); 
            pthread_mutex_lock(&mutex_colas);
        }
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

static void calcular_prioridad(t_job* job){
    double espera = obtener_tiempo_actual() - job->tiempo_de_ingreso_ready;
    double estimacion = job->estimacion_proxima_rafaga;
    if(estimacion > 0.0)
    job->prioridad = (espera + estimacion) / estimacion;
}

void calcular_prioridad_debug(t_job* job){
    double espera = obtener_tiempo_actual() - job->tiempo_de_ingreso_ready;
    double estimacion = job->estimacion_proxima_rafaga;
    if(estimacion > 0.0)
    job->prioridad = (espera + estimacion) / estimacion;
    log_info(logger_planificador, "## (%u) - Prioridad HRRN calculada: %.2f - Estimación próxima ráfaga: %.2f", 
         job->jid, job->prioridad, job->estimacion_proxima_rafaga);
}

static bool comparador_prioridad(void* a, void*b){
    t_job* job_a = (t_job*)a;
    t_job* job_b = (t_job*)b;

    calcular_prioridad(job_a);
    calcular_prioridad(job_b);

    return job_a->prioridad > job_b->prioridad;
}

void ordenar_cola_ready(t_list* cola_ready){
    list_sort(cola_ready, comparador_prioridad);
}

static t_job* extraer_proximo_job() {
    pthread_mutex_lock(&mutex_colas);
    t_job* job = NULL;
    
    if (list_size(cola_ready) > 0) {
        if(g_algoritmo == ALGO_HRRN){
            ordenar_cola_ready(cola_ready);
        }
        // Para FIFO y RR alcanza con FIFO puro sobre la cola
        job = list_remove(cola_ready, 0);
    }
    pthread_mutex_unlock(&mutex_colas);
    return job;
}


t_job* planificador_obtener_siguiente_job() {
    sem_wait(&sem_hay_ready);
    return extraer_proximo_job();
}

void planificador_finalizar_job(t_job* job, const char* motivo) {
    planificador_cambiar_estado(job, ESTADO_EXIT);


    //falta Tamaño máximo de memoria dinámica ocupada en un momento dado
    log_info(logger_planificador,
        "## (%u) finalizó su ejecución con motivo de %s. Estadísticas: "
        "Tiempo total de ejecución=%f, Tiempo acumulado de espera=%f, Tiempo acumulado para ingresa=%f, syscalls=%u, page_faults=%u, ready_a_exec=%u, ",
        job->jid, motivo, job->tiempo_total_de_ejecucion, job->tiempo_total_en_ready, job->tiempo_de_espera_en_new, job->cant_syscalls, job->cant_page_faults, job->cant_ready_a_exec);

    pthread_mutex_lock(&mutex_colas);
    list_remove_element(jobs_exec, job);
    pthread_mutex_unlock(&mutex_colas);

    sem_post(&sem_hay_cupo_multiprog); 
}