#ifndef BLOQUES_H_
#define BLOQUES_H_

#include <stdint.h>
#include <commons/log.h>
#include <sys/types.h>

off_t calcular_offset_bloque(uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio);
void* leer_bloque (char* path, uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloque_directorio, t_log* logger); 
void escribir_bloque(char* path, uint32_t numero_bloque, void* contenido, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);

#endif