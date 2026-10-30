#ifndef FILESYSTEM_H_
#define FILESYSTEM_H_

#include <stdint.h>
#include <commons/log.h>


#define FIRMA_FS "FAT32_TRAIN"
#define TAM_FIRMA 11

typedef struct __attribute__((packed)) {
    char firma[TAM_FIRMA];
    uint32_t tam_bloque;
    uint32_t cant_bloques;
    uint32_t cant_bloques_directorio;
} t_superbloque;

typedef struct __attribute__((packed)) {
    uint8_t estado; // 0 = libre, 1 = ocupado
    char nombre[23]; // nombre del checkpoint
    uint32_t tamanio; // tamanio en bytes del checkpoint
    uint32_t primer_bloque; // primer bloque de la cadena de la FAT
} t_entrada_directorio;

int inicializar_filesystem(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);
t_superbloque leer_superbloque(char* path, t_log* logger);

t_entrada_directorio* leer_directorio(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);

void escribir_entrada_directorio(char* path, uint32_t indice, t_entrada_directorio entrada, uint32_t cant_bloques, uint32_t tam_bloque, t_log* logger);

#endif

