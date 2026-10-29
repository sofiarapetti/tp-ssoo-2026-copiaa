#include "consola.h"
#include <stdio.h>
#include <string.h>
#include "filesystem.h"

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
    } else {
        log_info(args_consola -> logger, "Comando recibido: %s", linea);
    }

    
}
    return NULL; 
}
