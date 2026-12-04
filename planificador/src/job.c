#include <stdlib.h>
#include <string.h>
#include "job.h"
#include "planificador.h"

const char* estado_to_string(estado_job_e estado) {
    switch (estado) {
        case ESTADO_NEW:   return "NEW";
        case ESTADO_READY: return "READY";
        case ESTADO_EXEC:  return "EXEC";
        case ESTADO_BLOCK: return "BLOCK";
        case ESTADO_EXIT:  return "EXIT";
        default:           return "DESCONOCIDO";
    }
}

t_job* job_crear(uint32_t jid, char* path_pseudocodigo) {
    t_job* job = calloc(1, sizeof(t_job));
    job->jid = jid;
    job->estado = ESTADO_NEW;
    job->path_pseudocodigo = strdup(path_pseudocodigo);
    job->socket_core_asignado = -1;
    job->cant_syscalls = 0;
    job->cant_page_faults = 0;
    job->cant_ready_a_exec = 0;
    job->estimacion_proxima_rafaga = g_estimacion_inicial;
    job->prioridad = 1;
    job->asignaciones_memoria = list_create();
    job->tiempo_total_de_ejecucion = 0;
    job->tiempo_total_en_ready = 0;
    job->memoria_dinamica_actual = 0;
    job->memoria_dinamica_maxima = 0;

    memset(&job->contexto, 0, sizeof(contexto_ejecucion_t));
    job->contexto.id_del_job = jid;

    return job;
}

void job_destruir(t_job* job) {
    free(job->path_pseudocodigo);
    list_destroy_and_destroy_elements(job->asignaciones_memoria, free);
    free(job);
}