#ifndef JOB_H_
#define JOB_H_

#include <stdint.h>
#include <utils/utils.h>
#include <commons/collections/list.h>

typedef enum {
    ESTADO_NEW,
    ESTADO_READY,
    ESTADO_EXEC,
    ESTADO_BLOCK,
    ESTADO_EXIT
} estado_job_e;

typedef struct{
    uint32_t dir_logica;
    uint32_t tamanio;
} t_asignacion_memoria;
typedef struct {
    uint32_t jid;
    estado_job_e estado;
    contexto_ejecucion_t contexto;
    char* path_pseudocodigo;
    int socket_core_asignado; 

    // Para HRRN
    double estimacion_proxima_rafaga; //(S+W)/W
    double tiempo_de_espera; // Hace cuanto esta en ready
    double ultimo_tiempo_real_de_ejecucion;
    double ultimo_tiempo_total_de_ejecucion;
    double tiempo_de_ingreso_ready;
    double tiempo_de_ingreso_exec;
    double prioridad;
    
    double ingreso_a_new;

    // Estadísticas mínimas (falta Tamaño máximo de memoria dinámica ocupada en un momento dado)
    uint32_t cant_syscalls;
    uint32_t cant_page_faults;
    uint32_t cant_ready_a_exec;
    uint32_t memoria_dinamica_actual;
    uint32_t memoria_dinamica_maxima;
    t_list* asignaciones_memoria;

    double tiempo_total_de_ejecucion;
    double tiempo_total_en_ready;
    double tiempo_de_espera_en_new;

} t_job;

const char* estado_to_string(estado_job_e estado);
t_job* job_crear(uint32_t jid, char* path_pseudocodigo);
void job_destruir(t_job* job);

#endif