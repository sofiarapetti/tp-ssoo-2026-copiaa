#ifndef CONSOLA_H
#define CONSOLA_H 

#include <stdint.h>
#include <commons/log.h>

typedef struct {
    char* path_storage;
    uint32_t cant_bloques;
    uint32_t tam_bloque;
    uint32_t cant_bloques_directorio;
    t_log* logger;
} t_args_consola;

void* consola_storage(void* args);

#endif