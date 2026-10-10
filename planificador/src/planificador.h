#ifndef PLANIFICADOR_H_
#define PLANIFICADOR_H_

#include <pthread.h>
#include <semaphore.h>
#include <commons/collections/list.h>
#include <commons/log.h>
#include <commons/config.h>
#include "job.h"

typedef enum { ALGO_FIFO, ALGO_RR, ALGO_HRRN } algoritmo_e;

// Config leida
extern algoritmo_e g_algoritmo;
extern int g_rr_quantum;
extern int g_grado_multiprogramacion;
extern uint32_t g_proximo_jid;
extern double g_estimacion_inicial;
extern double g_HRRN_alpha;

// colas y sincronización
extern t_list* cola_new;
extern t_list* cola_ready;
extern t_list* jobs_exec;   
extern t_list* jobs_todos;  

extern pthread_mutex_t mutex_colas;
extern pthread_mutex_t mutex_placa;
extern sem_t sem_hay_ready;
extern sem_t sem_hay_cupo_multiprog;

extern t_log* logger_planificador;
extern t_config* config_planificador;
extern int fd_conexion_placa;
extern int fd_conexion_storage;

void planificador_inicializar(t_config* config);
uint32_t planificador_agregar_job_new(char* path_pseudocodigo);
t_job* planificador_buscar_job(uint32_t jid);
void planificador_cambiar_estado(t_job* job, estado_job_e nuevo_estado);

void* hilo_largo_plazo(void* arg);
t_job* planificador_obtener_siguiente_job(void);

void planificador_finalizar_job(t_job* job, const char* motivo);
void planificador_recibir_syscall_bloqueante(t_job* job, codigo_operacion_e motivo);

#endif