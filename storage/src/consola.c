#include "consola.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "filesystem.h"
#include "bloques.h"

static int hex_a_bytes(char* hex_string, uint8_t* buffer){
    int cant_bytes = strlen(hex_string) / 2;

    for(int i = 0;  i < cant_bytes; i++){
        sscanf(hex_string + (i*2), "%2hhx", &buffer[i]);
    }

    return cant_bytes;
}

void* consola_storage(void* args){
    t_args_consola* args_consola = (t_args_consola*) args;
    char linea [256];

    while(1){
        printf("> ");
        fflush(stdout);

        if (fgets(linea, sizeof(linea), stdin) == NULL) {
            continue;
        }

        linea[strcspn(linea, "\n")] = 0;

        if(strcmp(linea, "INFO") == 0) {
            t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
            printf("Firma: %s\n", superbloque.firma);
            printf("Tamanio de bloque: %u\n", superbloque.tam_bloque);
            printf("Cantidad de bloques: %u\n", superbloque.cant_bloques);
            printf("Bloques de directorio: %u\n", superbloque.cant_bloques_directorio);        
    } else if (strcmp(linea, "LS") == 0){
        t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
        uint32_t cant_entradas = (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
        t_entrada_directorio* directorio = leer_directorio(args_consola -> path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, args_consola -> logger);

        if(directorio != NULL){
            const char* borde = "+------------------------+------------+---------------+\n";
            printf("%s", borde);
            printf("| %-22s | %-10s | %-13s |\n", "Nombre", "Tamanio", "Primer bloque");
            printf("%s", borde);

            uint32_t cant_checkpoints = 0;
            for(uint32_t i=0; i < cant_entradas; i++){
                if(directorio[i].estado == 1){
                    printf("| %-22s | %10u | %13u |\n", directorio[i].nombre, directorio[i].tamanio, directorio[i].primer_bloque);
                    cant_checkpoints++;
                }
            }
            if(cant_checkpoints == 0){
                printf("|%*s%s%*s|\n", 18, "", "(directorio vacío)", 17, "");
            }

            printf("%s", borde);
            free(directorio);
        }

    } else if(strncmp(linea, "CAT ", 4)== 0){
        char nombre_buscado[23];
        uint32_t cant_bytes;
        int parseados = sscanf(linea, "CAT %22s %u", nombre_buscado, &cant_bytes);

        if(parseados != 2){
            printf("Uso: CAT <nombre> <cantBytes>\n");
        } else {
            t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
            uint32_t cant_entradas    = (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio*directorio = leer_directorio(args_consola -> path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, args_consola -> logger);

            t_entrada_directorio* encontrada = NULL;
            if(directorio != NULL){
                for(uint32_t i = 0; i < cant_entradas; i++){
                    if(directorio[i].estado == 1 && strcmp(directorio[i].nombre, nombre_buscado) == 0){
                        encontrada = &directorio[i];
                        break;
                    }
                }
            }

            if(encontrada == NULL){
                printf ("No existe el checkpoint %s\n", nombre_buscado);
            
            } else {
                uint32_t bloque_actual = encontrada -> primer_bloque;
                uint32_t bytes_leidos = 0;

                while(bloque_actual != FIN_DE_CADENA && bytes_leidos < cant_bytes){
                    log_info(args_consola -> logger, "## Acceso Bloque - Checkpoint: %s - Bloque: %u", nombre_buscado, bloque_actual);
                    void* contenido_bloque = leer_bloque(args_consola -> path_storage, bloque_actual, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, args_consola -> logger);

                    uint32_t bytes_a_mostrar = cant_bytes - bytes_leidos;
                    if(bytes_a_mostrar > superbloque.tam_bloque){
                        bytes_a_mostrar = superbloque.tam_bloque;
                    }

                    uint8_t* bytes = (uint8_t*) contenido_bloque;
                    for(uint32_t j = 0; j < bytes_a_mostrar; j++){
                        printf("%02X", bytes[j]);
                    }

                    bytes_leidos += bytes_a_mostrar;
                    free(contenido_bloque);

                    bloque_actual = leer_entrada_fat(args_consola -> path_storage, bloque_actual, superbloque.tam_bloque, args_consola -> logger);
                }
                printf("\n");
            }

            if(directorio != NULL){
                free(directorio);
            }
        }

    } else if(strncmp(linea, "WRITE ", 6)== 0){
        char nombre_buscado[23];
        char hex_content[41];
        int parseados = sscanf(linea,  "WRITE %22s %40s", nombre_buscado, hex_content);

        if(parseados != 2){
            printf("Uso: WRITE <nombre> <hexContent>\n");
        } else{
            uint8_t contenido[20];
            int cant_bytes =hex_a_bytes(hex_content, contenido);

            log_info(args_consola -> logger, "## Solicitud Guardar Checkpoint: %s", nombre_buscado);

            t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
            uint32_t cant_entradas = (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio* directorio= leer_directorio(args_consola -> path_storage,  superbloque.cant_bloques, superbloque.tam_bloque,superbloque.cant_bloques_directorio, args_consola -> logger);

            if(directorio != NULL){
                int indice_existente = -1;
                int indice_libre = -1;

                for(uint32_t i = 0; i < cant_entradas; i++){
                    if (directorio[i].estado == 1  && strcmp(directorio[i].nombre, nombre_buscado) == 0){
                        indice_existente = i;
                    }
                    if(directorio[i].estado == 0 && indice_libre == -1){
                        indice_libre = i;
                    }
                }

                int numero_bloque = -1;
                int indice_a_usar = -1;

                if(indice_existente != -1){
                    indice_a_usar = indice_existente;
                    numero_bloque= directorio[indice_existente].primer_bloque;

                } else if(indice_libre == -1){
                    printf("No hay  espacio en el directorio\n");

                    log_info(args_consola -> logger, "## ERROR - Directorio lleno al intentar guardar: %s", nombre_buscado);

                }else{
                    numero_bloque= buscar_bloque_libre(args_consola -> path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, args_consola -> logger);
                    if(numero_bloque == -1){
                        printf("No hay bloques de datos libres\n");

                        log_info(args_consola -> logger, "## ERROR - Falta de espacio en FAT al intentar guardar: %s",nombre_buscado);

                    } else{
                        indice_a_usar = indice_libre;
                    }
                        

                    
                }
        
            

            if(indice_a_usar != -1){
                uint8_t*  bloque_a_escribir =  calloc(1, superbloque.tam_bloque);
                memcpy(bloque_a_escribir, contenido, cant_bytes);

                log_info(args_consola -> logger, "## Acceso Bloque - Checkpoint: %s - Bloque: %u", nombre_buscado, numero_bloque);

                escribir_bloque(args_consola -> path_storage, numero_bloque, bloque_a_escribir,superbloque.cant_bloques, superbloque.tam_bloque,superbloque.cant_bloques_directorio, args_consola ->logger);
                free(bloque_a_escribir);

                escribir_entrada_fat(args_consola -> path_storage, numero_bloque, FIN_DE_CADENA, superbloque.tam_bloque, args_consola -> logger);

                t_entrada_directorio nueva_entrada;
                nueva_entrada.estado = 1;
                strncpy(nueva_entrada.nombre, nombre_buscado , 23);
                nueva_entrada.tamanio  = cant_bytes;
                nueva_entrada.primer_bloque = numero_bloque; 

                escribir_entrada_directorio(args_consola -> path_storage, indice_a_usar, nueva_entrada, superbloque.cant_bloques, superbloque.tam_bloque,  args_consola -> logger);

                printf("Checkpoint %s guardado (%d bytes)\n", nombre_buscado, cant_bytes);
                log_info(args_consola -> logger, "## Guardado Checkpoint: %s - Tamaño: %d completada", nombre_buscado, cant_bytes);
            }

            free(directorio);
        }
    }

} else if(strncmp(linea, "RM ", 3) == 0){
    char nombre_buscado[23];
    int  parseados = sscanf(linea, "RM %22s", nombre_buscado );

    if(parseados != 1){
        printf("Uso: RM <nombre>\n");
    }else{
        log_info(args_consola -> logger, "## Solicitud Eliminacion Checkpoint: %s", nombre_buscado);

        t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
        uint32_t cant_entradas = (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
        t_entrada_directorio* directorio= leer_directorio(args_consola -> path_storage,  superbloque.cant_bloques, superbloque.tam_bloque,superbloque.cant_bloques_directorio, args_consola -> logger);

        int indice_existente = -1;
        if(directorio != NULL){
            for(uint32_t i = 0; i < cant_entradas; i++){
                if (directorio[i].estado == 1  && strcmp(directorio[i].nombre, nombre_buscado) == 0){
                    indice_existente = i;
                    break;
        }
    }
}
    if(indice_existente == -1){
        printf("No existe el checkpoint %s\n", nombre_buscado);
    }else{
        
        uint32_t tamanio_eliminado = directorio[indice_existente].tamanio;
        uint32_t bloque_actual = directorio[indice_existente].primer_bloque;

        while(bloque_actual != FIN_DE_CADENA) {
            uint32_t siguiente_bloque = leer_entrada_fat(args_consola  -> path_storage, bloque_actual, superbloque.tam_bloque, args_consola ->logger);
            escribir_entrada_fat(args_consola  -> path_storage, bloque_actual, BLOQUE_LIBRE,superbloque.tam_bloque, args_consola -> logger);
            bloque_actual = siguiente_bloque;
        }

        t_entrada_directorio entrada_vacia;
        memset(&entrada_vacia, 0, sizeof(t_entrada_directorio));
        escribir_entrada_directorio(args_consola -> path_storage, indice_existente, entrada_vacia, superbloque.cant_bloques, superbloque.tam_bloque,args_consola ->logger);

        printf("Checkpoint %s borrado\n", nombre_buscado);

        log_info(args_consola -> logger, "## Eliminacion Checkpoint: %s - Tamaño: %u completada", nombre_buscado, tamanio_eliminado);
    }
        if(directorio != NULL){
            free(directorio);
        }
    
    }
}else {
        log_info(args_consola -> logger, "Comando recibido: %s", linea);
        }
    }

    return NULL; 
}
