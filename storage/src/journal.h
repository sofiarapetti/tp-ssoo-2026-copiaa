#ifndef JOURNAL_H_
#define JOURNAL_H_

#include <stdint.h>
#include <commons/log.h>
#include "filesystem.h"

typedef enum{
    REGISTRO_INICIO = 1,
    REGISTRO_MOD_BLOQUE,
    REGISTRO_MOD_FAT,
    REGISTRO_MOD_DIRECTORIO,
    REGISTRO_MARCA
} tipo_registro_journal_e;

typedef enum{
    MARCA_COMMIT = 1,
    MARCA_APPLIED,
} tipo_marca_e;

// Un registro del journal ya leído del archivo de texto (se usa en la recuperación).
typedef struct {
    uint32_t id_asiento;
    tipo_registro_journal_e tipo;

    uint32_t numero_bloque;
    uint8_t* contenido_bloque;   // memoria dinámica, del tamaño del bloque
    uint32_t tam_contenido;

    uint32_t numero_entrada_fat;
    uint32_t valor_fat;

    uint32_t indice_directorio;
    t_entrada_directorio entrada_directorio;

    tipo_marca_e marca;
}t_registro_journal;

uint32_t obtener_proximo_id_asiento(char* path_journal);

uint32_t iniciar_asiento(char* path_journal, t_log* logger);
void registrar_mod_bloque(char* path_journal, uint32_t id_asiento, uint32_t numero_bloque, void* contenido_bloque, uint32_t tam_bloque, t_log* logger);
void registrar_mod_fat(char* path_journal, uint32_t id_asiento, uint32_t numero_entrada_fat, uint32_t valor_fat, t_log* logger);
void registrar_mod_directorio(char* path_journal, uint32_t id_asiento, uint32_t indice_directorio, t_entrada_directorio entrada,t_log* logger);
void marcar_commit(char* path_journal, uint32_t id_asiento, t_log* logger);
void marcar_applied(char* path_journal, uint32_t id_asiento, t_log* logger);
void recuperar_journal(char* path_journal, char* path_storage, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger);

#endif