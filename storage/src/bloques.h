#ifndef BLOQUES_H_
#define BLOQUES_H_

#include <stdint.h>
#include <commons/log.h>
#include <sys/types.h>

#define BLOQUE_LIBRE 0x00000000
#define FIN_DE_CADENA 0x0FFFFFFF
#define BLOQUE_RESERVADO 0x0FFFFFFE

extern int retardo_acceso_bloque;
void esperar_acceso_bloque(void);


off_t calcular_offset_bloque(uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio);
void* leer_bloque (char* path, uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloque_directorio, t_log* logger); 
void escribir_bloque(char* path, uint32_t numero_bloque, void* contenido, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);

int buscar_bloque_libre(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);

uint32_t buscar_n_bloques_libres(char* path, uint32_t cant_necesarios, uint32_t* bloques_encontrados, uint32_t cant_bloques, uint32_t tam_bloque, t_log* logger);

uint32_t leer_entrada_fat(char* path, uint32_t numero_bloque, uint32_t tam_bloque, t_log* logger);

void escribir_entrada_fat(char* path, uint32_t numero_bloque, uint32_t valor, uint32_t tam_bloque, t_log* logger);

#endif