#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>

t_log* logger_placa;
t_config* config_placa;

void* atender_cliente_placa(void* socket_cliente_ptr) {
    int socket_cliente = *(int*)socket_cliente_ptr;
    free(socket_cliente_ptr);

   uint32_t tam_nombre = 0;
   if (recibir_paquete_seguro(socket_cliente, &tam_nombre, sizeof(uint32_t)) > 0){
        char* nombre_modulo = malloc(tam_nombre);
        if(recibir_paquete_seguro(socket_cliente, nombre_modulo, tam_nombre) > 0){
            log_info(logger_placa, "## Módulo: %s", nombre_modulo);

        }
        free(nombre_modulo);
   }

    codigo_operacion_e codigo_op;
    if(recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) >0){
        uint32_t tam_payload = 0;
        recibir_paquete_seguro(socket_cliente, &tam_payload, sizeof(uint32_t));

        char* buffer = malloc(tam_payload);
        recibir_paquete_seguro(socket_cliente, buffer, tam_payload);

        log_info(logger_placa, "## Paquete recibido - CodOp: %d | Tamaño: %u bytes | Contenido: \"%s\"",
                codigo_op, tam_payload, buffer);

        free(buffer);
    }
    while (recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
        // En futuros checks acá se procesarán FETCH_INSTRUCCION, REQUEST_FRAME, etc.
    }

    close(socket_cliente);
    return NULL;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printf("Uso: ./bin/placa [Archivo Config]\n");
        return EXIT_FAILURE;
    }

    logger_placa = log_create("placa.log", "PLACA", 1, LOG_LEVEL_INFO);
    config_placa = config_create(argv[1]);
    if (config_placa == NULL) {
        log_error(logger_placa, "No se pudo abrir el archivo de configuración: %s", argv[1]);
        return EXIT_FAILURE;
    }

    char* puerto_escucha = config_get_string_value(config_placa, "PUERTO_ESCUCHA");
    int socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_placa, "Placa escuchando en el puerto %s...", puerto_escucha);

    while (1) {
        int* socket_cliente = malloc(sizeof(int));
        *socket_cliente = accept(socket_servidor, NULL, NULL);
        if (*socket_cliente < 0) {
            free(socket_cliente);
            continue;
        }

        pthread_t hilo_atencion;
        pthread_create(&hilo_atencion, NULL, atender_cliente_placa, socket_cliente);
        pthread_detach(hilo_atencion);
    }

    config_destroy(config_placa);
    log_destroy(logger_placa);
    return EXIT_SUCCESS;
}
