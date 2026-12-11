#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>
#include "planificador.h"
#include "core_handler.h"
#include "servicios.h"
#include <signal.h>

t_log* logger_planificador;
t_config* config_planificador;

int fd_conexion_placa = -1;
int fd_conexion_storage = -1;

int main(int argc, char* argv[]) {
    signal(SIGPIPE, SIG_IGN);
    if (argc < 3) {
        printf("Uso: ./bin/planificador [Archivo Config] [Path Job Inicial]\n");
        return EXIT_FAILURE;
    }
    config_planificador = config_create(argv[1]);
    if (config_planificador == NULL) {
        fprintf(stderr, "No se pudo abrir el archivo de configuración: %s\n", argv[1]);
        return EXIT_FAILURE;
    }

    char* log_level_str = config_get_string_value(config_planificador, "LOG_LEVEL");
    logger_planificador = log_create("planificador.log", "PLANIFICADOR", 1, log_level_from_string(log_level_str));

    planificador_inicializar(config_planificador);
    servicios_inicializar();

    char* ip_placa = config_get_string_value(config_planificador, "IP_PLACA");
    char* puerto_placa = config_get_string_value(config_planificador, "PUERTO_PLACA");
    char* ip_storage = config_get_string_value(config_planificador, "IP_STORAGE");
    char* puerto_storage = config_get_string_value(config_planificador, "PUERTO_STORAGE");

    fd_conexion_placa = conectar_a_servidor(ip_placa, puerto_placa);
    if (fd_conexion_placa < 0) {
        log_error(logger_planificador, "No se pudo conectar a la Placa (%s:%s)", ip_placa, puerto_placa);
        return EXIT_FAILURE;
    }
    char presentacion[] = "Planificador";
    uint32_t tam_presentacion = sizeof(presentacion);
    enviar_paquete_seguro(fd_conexion_placa, &tam_presentacion, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_placa, presentacion, tam_presentacion);

        fd_conexion_storage = conectar_a_servidor(ip_storage, puerto_storage);
    if (fd_conexion_storage < 0) {
        log_error(logger_planificador, "No se pudo conectar al Storage (%s:%s)", ip_storage, puerto_storage);
        return EXIT_FAILURE;
    }
    enviar_paquete_seguro(fd_conexion_storage, &tam_presentacion, sizeof(uint32_t));
    enviar_paquete_seguro(fd_conexion_storage, presentacion, tam_presentacion);

    
    planificador_agregar_job_new(argv[2]);

    
    pthread_t hilo_lp;
    pthread_create(&hilo_lp, NULL, hilo_largo_plazo, NULL);
    pthread_detach(hilo_lp);

    
    char* puerto_escucha = config_get_string_value(config_planificador, "PUERTO_ESCUCHA");
    int socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_planificador, "Planificador listo y escuchando Cores en el puerto %s...", puerto_escucha);

    while (1) {
        int* socket_core = malloc(sizeof(int));
        *socket_core = accept(socket_servidor, NULL, NULL);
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