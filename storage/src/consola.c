#include "consola.h"
#include <stdio.h>
#include <string.h>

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

        log_info(args_consola -> logger, "Comando recibido: %s", linea);
    }

    return NULL; 
}