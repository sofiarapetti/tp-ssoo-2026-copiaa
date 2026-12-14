#include <stdio.h>
#include <unistd.h>
#include "journal.h"
#include <string.h>
#include <stdlib.h>
#include "bloques.h"

// El journal es un archivo de texto con una línea por registro:
//
//   RECORD_STARTED: <id>
//   OP_DIR: <id> - Directorio <indice> - Checkpoint "<nombre>" - Tamaño <bytes> - Bloque Inicial 0x<hex> - Estado <0|1>
//   OP_FAT: <id> - Entrada 0x<hex> -> Valor 0x<hex>
//   OP_WRITE: <id> - Bloque 0x<hex> - Contenido: <bytes del bloque en hexadecimal>
//   RECORD_COMMITED <id>
//   RECORD_APPLIED <id>
//
// Cada línea lleva el id del asiento para poder agruparlas al recuperar.

// Agrega una línea al journal y garantiza que quede en disco (fwrite + fflush + fsync).
static void escribir_linea_journal(char* path_journal, const char* linea, t_log* logger){
    FILE* archivo = fopen(path_journal, "a");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el journal: %s", path_journal);
        return;
    }

    fwrite(linea, 1, strlen(linea), archivo);
    fflush(archivo);
    fsync(fileno(archivo));
    fclose(archivo);
}

uint32_t obtener_proximo_id_asiento(char* path_journal){
    FILE* archivo = fopen(path_journal, "r");
    if(archivo == NULL){
        return 1;
    }

    uint32_t mayor_id = 0;
    char* linea = NULL;
    size_t capacidad = 0;
    uint32_t id;

    while(getline(&linea, &capacidad, archivo) != -1){
        if(sscanf(linea, "RECORD_STARTED: %u", &id) == 1 && id > mayor_id){
            mayor_id = id;
        }
    }
    free(linea);
    fclose(archivo);

    return mayor_id + 1;
}

uint32_t iniciar_asiento(char* path_journal, t_log* logger){
    uint32_t id_asiento = obtener_proximo_id_asiento(path_journal);

    char linea[64];
    snprintf(linea, sizeof(linea), "RECORD_STARTED: %u\n", id_asiento);
    escribir_linea_journal(path_journal, linea, logger);

    log_info(logger, "## Asiento iniciado: %u", id_asiento);
    return id_asiento;
}

void registrar_mod_bloque(char* path_journal, uint32_t id_asiento, uint32_t numero_bloque, void* contenido_bloque, uint32_t tam_bloque, t_log* logger){
    // El contenido se guarda en hexadecimal: 2 caracteres por byte (sirve para cualquier TAM_BLOQUE).
    size_t tam_linea = 96 + (size_t) tam_bloque * 2;
    char* linea = malloc(tam_linea);
    int escritos = snprintf(linea, tam_linea, "OP_WRITE: %u - Bloque 0x%08X - Contenido: ", id_asiento, numero_bloque);

    uint8_t* bytes = (uint8_t*) contenido_bloque;
    for(uint32_t i = 0; i < tam_bloque; i++){
        escritos += snprintf(linea + escritos, tam_linea - escritos, "%02X", bytes[i]);
    }
    snprintf(linea + escritos, tam_linea - escritos, "\n");

    escribir_linea_journal(path_journal, linea, logger);
    free(linea);

    log_info(logger, "## Asiento: %u - Modificacion: Bloque 0x%08X", id_asiento, numero_bloque);
}

void registrar_mod_fat(char* path_journal, uint32_t id_asiento, uint32_t numero_entrada_fat, uint32_t valor_fat, t_log* logger){
    char linea[96];
    snprintf(linea, sizeof(linea), "OP_FAT: %u - Entrada 0x%08X -> Valor 0x%08X\n", id_asiento, numero_entrada_fat, valor_fat);
    escribir_linea_journal(path_journal, linea, logger);

    log_info(logger, "## Asiento: %u - Modificacion: FAT Entrada 0x%08X -> Valor 0x%08X", id_asiento, numero_entrada_fat, valor_fat);
}

void registrar_mod_directorio(char* path_journal, uint32_t id_asiento, uint32_t indice_directorio, t_entrada_directorio entrada, t_log* logger){
    char nombre[sizeof(entrada.nombre) + 1];
    memcpy(nombre, entrada.nombre, sizeof(entrada.nombre));
    nombre[sizeof(entrada.nombre)] = '\0';

    char linea[192];
    snprintf(linea, sizeof(linea), "OP_DIR: %u - Directorio %u - Checkpoint \"%s\" - Tamaño %u - Bloque Inicial 0x%08X - Estado %u\n",
             id_asiento, indice_directorio, nombre, entrada.tamanio, entrada.primer_bloque, entrada.estado);
    escribir_linea_journal(path_journal, linea, logger);

    log_info(logger, "## Asiento: %u - Modificacion: Directorio %u - Checkpoint \"%s\"", id_asiento, indice_directorio, nombre);
}

void marcar_commit(char* path_journal, uint32_t id_asiento, t_log* logger){
    char linea[64];
    snprintf(linea, sizeof(linea), "RECORD_COMMITED %u\n", id_asiento);
    escribir_linea_journal(path_journal, linea, logger);

    log_info(logger, "## Nueva marca en asiento: %u: - COMMIT", id_asiento);
}

void marcar_applied(char* path_journal, uint32_t id_asiento, t_log* logger){
    char linea[64];
    snprintf(linea, sizeof(linea), "RECORD_APPLIED %u\n", id_asiento);
    escribir_linea_journal(path_journal, linea, logger);

    log_info(logger, "## Nueva marca en asiento: %u: - APPLIED", id_asiento);
}

// Convierte una línea del journal en un registro. Devuelve 1 si la pudo interpretar.
static int parsear_linea_journal(char* linea, uint32_t tam_bloque, t_registro_journal* registro){
    memset(registro, 0, sizeof(t_registro_journal));
    int posicion = 0;

    if(sscanf(linea, "RECORD_STARTED: %u", &registro->id_asiento) == 1){
        registro->tipo = REGISTRO_INICIO;
        return 1;
    }
    if(sscanf(linea, "RECORD_COMMITED %u", &registro->id_asiento) == 1){
        registro->tipo = REGISTRO_MARCA;
        registro->marca = MARCA_COMMIT;
        return 1;
    }
    if(sscanf(linea, "RECORD_APPLIED %u", &registro->id_asiento) == 1){
        registro->tipo = REGISTRO_MARCA;
        registro->marca = MARCA_APPLIED;
        return 1;
    }
    if(sscanf(linea, "OP_FAT: %u - Entrada 0x%X -> Valor 0x%X", &registro->id_asiento, &registro->numero_entrada_fat, &registro->valor_fat) == 3){
        registro->tipo = REGISTRO_MOD_FAT;
        return 1;
    }
    if(sscanf(linea, "OP_WRITE: %u - Bloque 0x%X - Contenido: %n", &registro->id_asiento, &registro->numero_bloque, &posicion) == 2 && posicion > 0){
        char* hexa = linea + posicion;
        registro->tipo = REGISTRO_MOD_BLOQUE;
        registro->tam_contenido = tam_bloque;
        registro->contenido_bloque = calloc(1, tam_bloque);
        for(uint32_t i = 0; i < tam_bloque && hexa[i * 2] != '\0' && hexa[i * 2] != '\n'; i++){
            sscanf(hexa + i * 2, "%2hhX", &registro->contenido_bloque[i]);
        }
        return 1;
    }
    if(sscanf(linea, "OP_DIR: %u - Directorio %u - Checkpoint \"%n", &registro->id_asiento, &registro->indice_directorio, &posicion) == 2 && posicion > 0){
        // El nombre puede estar vacío (entrada liberada), por eso se copia a mano hasta la comilla.
        char* inicio_nombre = linea + posicion;
        char* fin_nombre = strchr(inicio_nombre, '"');
        if(fin_nombre == NULL) return 0;

        size_t largo = fin_nombre - inicio_nombre;
        if(largo > sizeof(registro->entrada_directorio.nombre)) largo = sizeof(registro->entrada_directorio.nombre);
        memcpy(registro->entrada_directorio.nombre, inicio_nombre, largo);

        unsigned int estado = 0;
        if(sscanf(fin_nombre, "\" - Tamaño %u - Bloque Inicial 0x%X - Estado %u",
                  &registro->entrada_directorio.tamanio, &registro->entrada_directorio.primer_bloque, &estado) != 3){
            return 0;
        }
        registro->entrada_directorio.estado = (uint8_t) estado;
        registro->tipo = REGISTRO_MOD_DIRECTORIO;
        return 1;
    }
    return 0;
}

void recuperar_journal(char* path_journal, char* path_storage, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger){
    FILE* archivo = fopen(path_journal, "r");
    if(archivo == NULL){
        return; // como todavia no existe el journal todavia no hay nada para recuperar
    }

    // Se leen todas las líneas del journal en orden cronológico.
    t_registro_journal* registros = NULL;
    uint32_t cant_registros = 0;
    char* linea = NULL;
    size_t capacidad = 0;
    t_registro_journal registro;

    while(getline(&linea, &capacidad, archivo) != -1){
        if(parsear_linea_journal(linea, tam_bloque, &registro)){
            registros = realloc(registros, sizeof(t_registro_journal) * (cant_registros + 1));
            registros[cant_registros++] = registro;
        }
    }
    free(linea);
    fclose(archivo);

    if(cant_registros == 0){
        free(registros);
        return;
    }

    uint32_t id_maximo = 0;
    for(uint32_t i = 0; i < cant_registros; i++){
        if(registros[i].id_asiento > id_maximo){
            id_maximo = registros[i].id_asiento;
        }
    }

    for(uint32_t id = 1; id <= id_maximo; id++){
        int tiene_commit = 0;
        int tiene_applied = 0;

        for(uint32_t i = 0; i < cant_registros; i++){
            if(registros[i].id_asiento == id && registros[i].tipo == REGISTRO_MARCA){
                if(registros[i].marca == MARCA_COMMIT){
                    tiene_commit = 1;
                }
                if(registros[i].marca == MARCA_APPLIED){
                    tiene_applied = 1;
                }
            }
        }

        // Sin commit, o con commit y applied: se descarta. Con commit y sin applied: se re-aplica.
        if(!tiene_commit || tiene_applied){
            log_info(logger, "## Recuperación - Asiento: %u - DESCARTADO", id);
            continue;
        }

        for(uint32_t i = 0; i < cant_registros; i++){
            if(registros[i].id_asiento != id){
                continue;
            }

            if(registros[i].tipo == REGISTRO_MOD_BLOQUE){
                escribir_bloque(path_storage, registros[i].numero_bloque, registros[i].contenido_bloque, cant_bloques, tam_bloque, cant_bloques_directorio, logger);
            }else if (registros[i].tipo == REGISTRO_MOD_FAT){
                escribir_entrada_fat(path_storage, registros[i].numero_entrada_fat, registros[i].valor_fat, tam_bloque, logger);
            }else if (registros[i].tipo == REGISTRO_MOD_DIRECTORIO){
                escribir_entrada_directorio(path_storage, registros[i].indice_directorio, registros[i].entrada_directorio, cant_bloques, tam_bloque, logger);
            }
        }

        marcar_applied(path_journal, id, logger);

        log_info(logger, "## Recuperación - Asiento: %u - APLICADO", id);
    }

    for(uint32_t i = 0; i < cant_registros; i++){
        free(registros[i].contenido_bloque);
    }
    free(registros);
}
