#ifndef JOB_H_
#define JOB_H_

#include <stdint.h>
#include <utils/utils.h>

typedef enum {
    ESTADO_NEW,
    ESTADO_READY,
    ESTADO_EXEC,
    ESTADO_BLOCK,
    ESTADO_EXIT
} estado_job_e;

typedef struct {
    uint32_t jid;
    estado_job_e estado;
    contexto_ejecucion_t contexto;
    char* path_pseudocodigo;
    int socket_core_asignado; 

    // Estadísticas mínimas
    uint32_t cant_syscalls;
    uint32_t cant_page_faults;
    uint32_t cant_ready_a_exec;
} t_job;

const char* estado_to_string(estado_job_e estado);
t_job* job_crear(uint32_t jid, char* path_pseudocodigo);
void job_destruir(t_job* job);

#endif