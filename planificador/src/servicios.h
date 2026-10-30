#ifndef SERVICIOS_H_
#define SERVICIOS_H_

#include <stdint.h>
#include <commons/collections/list.h>
#include "job.h"

typedef struct{
    uint32_t direccion_fisica;
    uint32_t tamanio;
} par_memoria_t;

void servicios_inicializar(void);
int servicios_es_servicio(char* nombre_syscall);
void servicios_encolar(char* nombre_syscall, t_job* job, char* parametro, t_list* pares);

#endif