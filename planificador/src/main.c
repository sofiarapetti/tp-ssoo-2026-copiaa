#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>

t_log* logger_planificador;
t_config* config_planificador;
int fd_conexion_placa = -1;
int fd_conexion_storage = -1;

void* atender_core(void* socket_core_ptr) {
    int socket_core = *(int*)socket_core_ptr;
    free(socket_core_ptr);

   uint32_t tam_nombre = 0;
   if (recibir_paquete_seguro(socket_core, &tam_nombre, sizeof(uint32_t)) > 0){
        char* nombre_modulo = malloc(tam_nombre);
        if(recibir_paquete_seguro(socket_core, nombre_modulo, tam_nombre) > 0){
            log_info(logger_planificador, "## Módulo: %s", nombre_modulo);

        }
        free(nombre_modulo);
   }


    codigo_operacion_e codigo_op;
    if (recibir_paquete_seguro(socket_core, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
        uint32_t tam_payload = 0;
        recibir_paquete_seguro(socket_core, &tam_payload, sizeof(uint32_t));

        char* buffer = malloc(tam_payload);
        recibir_paquete_seguro(socket_core, buffer, tam_payload);

        log_info(logger_planificador, "## Paquete recibido de Core - CodOp: %d | Tamaño: %u bytes | Contenido: \"%s\"",
                 codigo_op, tam_payload, buffer);

        free(buffer);
    }

    while (recibir_paquete_seguro(socket_core, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
       //queda para syscalls
    }

    close(socket_core);
    return NULL;
}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        printf("Uso: ./bin/planificador [Archivo Config] [Path Job Inicial]\n");
        return EXIT_FAILURE;
    }

    logger_planificador = log_create("planificador.log", "PLANIFICADOR", 1, LOG_LEVEL_INFO);
    config_planificador = config_create(argv[1]);
    if (config_planificador == NULL) {
        log_error(logger_planificador, "No se pudo abrir el archivo de configuración: %s", argv[1]);
        return EXIT_FAILURE;
    }

    char* ip_placa = config_get_string_value(config_planificador, "IP_PLACA");
    char* puerto_placa = config_get_string_value(config_planificador, "PUERTO_PLACA");
    char* ip_storage = config_get_string_value(config_planificador, "IP_STORAGE");
    char* puerto_storage = config_get_string_value(config_planificador, "PUERTO_STORAGE");

    // Conexión a Placa y Handshake
    fd_conexion_placa = conectar_a_servidor(ip_placa, puerto_placa);
    if (fd_conexion_placa >= 0) {
        char presentacion[] = "Planificador";
        uint32_t tam_presentacion = sizeof(presentacion);
        enviar_paquete_seguro(fd_conexion_placa, &tam_presentacion, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_placa, presentacion, tam_presentacion);
        
    }

    // Conexión a Storage y Handshake
    fd_conexion_storage = conectar_a_servidor(ip_storage, puerto_storage);
    if (fd_conexion_storage >= 0) {
        char presentacion[] = "Planificador";
        uint32_t tam_presentacion = sizeof(presentacion);
        enviar_paquete_seguro(fd_conexion_storage, &tam_presentacion, sizeof(uint32_t));
        enviar_paquete_seguro(fd_conexion_storage, presentacion, tam_presentacion);
        
    }

    // Servidor de Cores
    char* puerto_escucha = config_get_string_value(config_planificador, "PUERTO_ESCUCHA");
    int socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_planificador, "Planificador listo y escuchando Cores en el puerto %s...", puerto_escucha);

    while (1) {
        int* socket_core = malloc(sizeof(int));
        log_info(logger_planificador, "Esperando nueva conexión en accept()...");
        *socket_core = accept(socket_servidor, NULL, NULL);
        log_info(logger_planificador, "Conexión aceptada en FD: %d", *socket_core);
        if (*socket_core < 0) {
            free(socket_core);
            continue;
        }

        pthread_t hilo_core;
        pthread_create(&hilo_core, NULL, atender_core, socket_core);
        pthread_detach(hilo_core);
    }

    config_destroy(config_planificador);
    log_destroy(logger_planificador);
    return EXIT_SUCCESS;
}