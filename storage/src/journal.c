#include <stdio.h>
#include <unistd.h>
#include "journal.h"
#include <string.h>
#include <stdlib.h>
#include "bloques.h"

void escribir_registro_journal(char* path_journal, t_registro_journal registro, t_log* logger){
    FILE* archivo = fopen(path_journal, "ab");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el journal: %s", path_journal);
        return;
    }

    fwrite(&registro, sizeof(t_registro_journal), 1, archivo); //escribe el registro completo con su tamaño fijo
    fflush(archivo); // los dos garantizan que quede escrito en disco.
    fsync(fileno(archivo));
    fclose(archivo);

    switch(registro.tipo){
        case REGISTRO_INICIO:
            log_info(logger, "##Asiento iniciado: %u", registro.id_asiento);
            break;

        case REGISTRO_MOD_BLOQUE:
            log_info(logger, "##Asiento: %u - Modificacion: Bloque %u", registro.id_asiento, registro.numero_bloque);
            break;

        case REGISTRO_MOD_FAT:
            log_info(logger, "##Asiento: %u - Modificacion: FAT entrada %u", registro.id_asiento, registro.numero_entrada_fat);
            break;
        
        case REGISTRO_MOD_DIRECTORIO:
            log_info(logger, "##Asiento: %u - Modificacion: Directorio indice %u", registro.id_asiento, registro.indice_directorio);
            break;

        case REGISTRO_MARCA:
             if(registro.marca == MARCA_COMMIT){
                log_info(logger, "## Nueva marca en asiento: %u: - COMMIT", registro.id_asiento);

             }else{
                log_info(logger, "## Nueva marca en asiento: %u: - APPLIED", registro.id_asiento);
             }
             break;
    }
}

uint32_t obtener_proximo_id_asiento(char* path_journal){
    FILE* archivo = fopen(path_journal, "rb");
    if(archivo == NULL){
        return 1; 
    }

    uint32_t mayor_id = 0;
    t_registro_journal registro;

    while(fread(&registro, sizeof(t_registro_journal), 1, archivo)==1){
        if(registro.id_asiento > mayor_id){
            mayor_id = registro.id_asiento;
        }
    }
    fclose(archivo);

    return mayor_id +1;
}

uint32_t iniciar_asiento(char* path_journal, t_log* logger){
    uint32_t id_asiento = obtener_proximo_id_asiento(path_journal);

    t_registro_journal registro;
    memset(&registro, 0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo= REGISTRO_INICIO;

    escribir_registro_journal(path_journal, registro, logger);

    return id_asiento;
}

void registrar_mod_bloque(char* path_journal, uint32_t id_asiento, uint32_t numero_bloque, void* contenido_bloque, uint32_t tam_bloque, t_log* logger){
    t_registro_journal registro;
    memset(&registro,0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo = REGISTRO_MOD_BLOQUE;
    registro.numero_bloque = numero_bloque;
    memcpy(registro.contenido_bloque, contenido_bloque, tam_bloque);

    escribir_registro_journal(path_journal,registro,logger);
}

void registrar_mod_fat(char* path_journal, uint32_t id_asiento, uint32_t numero_entrada_fat, uint32_t valor_fat, t_log* logger){
    t_registro_journal registro;
    memset(&registro,0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo = REGISTRO_MOD_FAT;
    registro.numero_entrada_fat= numero_entrada_fat;
    registro.valor_fat = valor_fat;

    escribir_registro_journal(path_journal,registro,logger);
}

void registrar_mod_directorio(char* path_journal, uint32_t id_asiento, uint32_t indice_directorio,t_entrada_directorio entrada, t_log* logger){
    t_registro_journal registro;
    memset(&registro,0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo = REGISTRO_MOD_DIRECTORIO;
    registro.indice_directorio= indice_directorio;
    registro.entrada_directorio= entrada;

    escribir_registro_journal(path_journal,registro,logger);

}

void marcar_commit(char* path_journal, uint32_t id_asiento, t_log* logger){
    t_registro_journal registro;
    memset(&registro,0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo = REGISTRO_MARCA;
    registro.marca = MARCA_COMMIT;

    escribir_registro_journal(path_journal,registro,logger);
}

void marcar_applied(char* path_journal, uint32_t id_asiento, t_log* logger){
    t_registro_journal registro;
    memset(&registro,0, sizeof(t_registro_journal));
    registro.id_asiento = id_asiento;
    registro.tipo = REGISTRO_MARCA;
    registro.marca = MARCA_APPLIED;

    escribir_registro_journal(path_journal,registro,logger);
}

void recuperar_journal(char* path_journal, char* path_storage, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger){
    FILE* archivo = fopen(path_journal, "rb");
    if(archivo == NULL){
        log_error(logger, "## DEBUG - no se pudo abrir el journal en: %s", path_journal);
        return; // como todavia no existe el journal todavia no hay nada para recuperar 
    }

    uint32_t cant_registros = 0;
    t_registro_journal registro;
    while(fread(&registro, sizeof(t_registro_journal), 1, archivo) == 1){
        cant_registros++;//contamos cuantos registros hay en total
    }
    log_info(logger, "##DEBUG - cantidad de registros leidos del journal: %u", cant_registros);

    if(cant_registros == 0){
        fclose(archivo);
        return; 
    }

    t_registro_journal* registros = malloc(sizeof(t_registro_journal) * cant_registros);
    fseek(archivo, 0, SEEK_SET);
    fread(registros, sizeof(t_registro_journal), cant_registros, archivo);
    fclose(archivo);

    uint32_t id_maximo = 0;
    for(uint32_t i = 0; i < cant_registros; i++){
        if(registros[i].id_asiento > id_maximo){
            id_maximo = registros[i].id_asiento;
        }
    }

    for(uint32_t id = 1;id <= id_maximo; id++){
        int tiene_commit = 0;
        int tiene_applied = 0;

        for(uint32_t i= 0; i < cant_registros; i++){
            if(registros[i].id_asiento == id && registros[i].tipo == REGISTRO_MARCA){
                if(registros[i].marca == MARCA_COMMIT){
                    tiene_commit = 1;
            }
                if(registros[i].marca == MARCA_APPLIED){
                    tiene_applied = 1;
            }
        }
    }

    if(!tiene_commit || tiene_applied){
        log_info(logger, "## Recuperacion - Asiento: %u - DESCARTADO", id);
        continue; 
    }

    for(uint32_t i= 0; i<cant_registros; i++){
        if(registros[i].id_asiento != id){
            continue;
        }
    

    if(registros[i].tipo== REGISTRO_MOD_BLOQUE){
        escribir_bloque(path_storage, registros[i].numero_bloque, registros[i].contenido_bloque, cant_bloques, tam_bloque, cant_bloques_directorio, logger);
    }else if (registros[i].tipo == REGISTRO_MOD_FAT){
        escribir_entrada_fat(path_storage, registros[i].numero_entrada_fat, registros[i].valor_fat, tam_bloque, logger);
    }else if (registros[i].tipo == REGISTRO_MOD_DIRECTORIO){
        escribir_entrada_directorio(path_storage, registros[i].indice_directorio, registros[i].entrada_directorio, cant_bloques,tam_bloque, logger);
        }
    }

    marcar_applied(path_journal, id, logger);

    log_info(logger, "## Recuperacion - Asiento: %u - APLICADO", id);
    }

    free(registros);
}


