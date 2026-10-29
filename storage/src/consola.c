#include "consola.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "filesystem.h"
#include "bloques.h"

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
            for(uint32_t i=0; i < cant_entradas; i++){
                if(directorio[i].estado == 1){
                    printf ("Nombre: %s | Tamanio: %u | Primer bloque: %u\n",directorio[i].nombre,  directorio[i].tamanio, directorio[i].primer_bloque);
                }
            }
            free(directorio);
        }

    } else if(strncmp(linea, "CAT ", 4)== 0){
        char nombre_buscado[23];
        uint32_t cant_bytes;
        int parseados = sscanf(linea, "CAT %22 %u", nombre_buscado, &cant_bytes);

        if(parseados != 2){
            printf("Uso: CAT <nombre> <cantBytes>\n");
        } else {
            t_superbloque superbloque = leer_superbloque(args_consola -> path_storage, args_consola -> logger);
            uint32_t cant_entradas    = (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio*directorio = leer_directorio(args_consola -> path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, args_consola -> logger);

            t_entrada_directorio* encontrada = NULL;
        }

    }

    
    
    else {
        log_info(args_consola -> logger, "Comando recibido: %s", linea);
    }
    }

    return NULL; 
}
