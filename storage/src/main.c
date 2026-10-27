#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>
#include "filesystem.h"
#include "bloques.h"
#include <sys/stat.h>
#include "consola.h"

t_log* logger_storage;
t_config* config_storage;

void* atender_cliente_storage(void* socket_cliente_ptr) {
    int socket_cliente = *(int*)socket_cliente_ptr;
    free(socket_cliente_ptr);

   uint32_t tam_nombre = 0;
   if (recibir_paquete_seguro(socket_cliente, &tam_nombre, sizeof(uint32_t)) > 0){
        char* nombre_modulo = malloc(tam_nombre);
        if(recibir_paquete_seguro(socket_cliente, nombre_modulo, tam_nombre) > 0){
            log_info(logger_storage, "## Módulo: %s", nombre_modulo);

        }
        free(nombre_modulo);
   }

    codigo_operacion_e codigo_op;
    while (recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
        
    }

    close(socket_cliente);
    return NULL;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printf("Uso: ./bin/storage [Archivo Config]\n");
        return EXIT_FAILURE;
    }

    logger_storage = log_create("storage.log", "STORAGE", 1, LOG_LEVEL_INFO);
    config_storage = config_create(argv[1]);
    if (config_storage == NULL) {
        log_error(logger_storage, "No se pudo abrir el archivo de configuración: %s", argv[1]);
        return EXIT_FAILURE;
    }


    char* path_storage_dir = config_get_string_value(config_storage, "PATH_STORAGE");

    struct stat st = {0};
    if (stat(path_storage_dir, &st) == -1){
        mkdir(path_storage_dir, 0755);
        log_info(logger_storage, "Se creo la carpeta de storage: %s", path_storage_dir);
    }

    char path_storage[256];
    if (path_storage_dir[strlen(path_storage_dir) -1] == "/"[0]){
        snprintf(path_storage, sizeof(path_storage), "%sbloques.dat", path_storage_dir);
    } else {
        snprintf(path_storage, sizeof(path_storage), "%s/bloques.dat", path_storage_dir);
    }


    int cant_bloques = config_get_int_value(config_storage, "CANT_BLOQUES");
    int tam_bloque = config_get_int_value(config_storage, "TAM_BLOQUE");
    int cant_bloques_directorio = config_get_int_value(config_storage, "BLOQUES_DIRECTORIO");

    if(!inicializar_filesystem(path_storage, cant_bloques,tam_bloque, cant_bloques_directorio, logger_storage)){
        log_error(logger_storage, "No se pudo inicializar el filesystem.");
        return EXIT_FAILURE;
    }

    char* puerto_escucha = config_get_string_value(config_storage, "PUERTO_ESCUCHA");
    int socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_storage, "Storage escuchando en el puerto %s...", puerto_escucha);

    //arma el bloque de datos para el hilo de consola y lo lanza en paralelo, asi no bloquea el accept() de abajo. 
    t_args_consola args_consola;
    args_consola.path_storage= path_storage;
    args_consola.cant_bloques= cant_bloques;
    args_consola.tam_bloque = tam_bloque;
    args_consola.cant_bloques_directorio = cant_bloques_directorio;
    args_consola.logger = logger_storage;

    pthread_t hilo_consola;
    pthread_create(&hilo_consola, NULL, consola_storage, &args_consola);



    while (1) {
        int* socket_cliente = malloc(sizeof(int));
        *socket_cliente = accept(socket_servidor, NULL, NULL);
        if (*socket_cliente < 0) {
            free(socket_cliente);
            continue;
        }

        pthread_t hilo_atencion;
        pthread_create(&hilo_atencion, NULL, atender_cliente_storage, socket_cliente);
        pthread_detach(hilo_atencion);
    }

    config_destroy(config_storage);
    log_destroy(logger_storage);
    return EXIT_SUCCESS;

}
