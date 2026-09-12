#include <stdio.h>
#include <stdlib.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>


t_log* logger_core;
t_config* config_core;

int main(int argc, char* argv[]) {
    if (argc < 3) {
        printf("Uso: ./bin/core [Archivo Config] [Identificador]\n");
        return EXIT_FAILURE;
    }

    char nombre_log[64];
    snprintf(nombre_log, sizeof(nombre_log), "core_%s.log", argv[2]);
    logger_core = log_create(nombre_log, "CORE", 1, LOG_LEVEL_INFO);

    config_core = config_create(argv[1]);
    if (config_core == NULL) {
        log_error(logger_core, "No se pudo abrir el archivo de configuración: %s", argv[1]);
        return EXIT_FAILURE;
    }

    char* ip_planificador = config_get_string_value(config_core, "IP_PLANIFICADOR");
    char* puerto_planificador = config_get_string_value(config_core, "PUERTO_PLANIFICADOR");
    char* ip_placa = config_get_string_value(config_core, "IP_PLACA");
    char* puerto_placa = config_get_string_value(config_core, "PUERTO_PLACA");

    // Conexión a Planificador
    int socket_planificador = conectar_a_servidor(ip_planificador, puerto_planificador);
    if (socket_planificador >= 0) {
        char presentacion[] = "Core";
        uint32_t tam_presentacion = sizeof(presentacion);
        enviar_paquete_seguro(socket_planificador, &tam_presentacion,sizeof(uint32_t));
        enviar_paquete_seguro(socket_planificador,presentacion, tam_presentacion);
        log_info(logger_core, "## Conectado a Planificador exitosamente");
    }
    // Prueba de envío de paquete serializado
    codigo_operacion_e codigo_test = MENSAJE_HANDSHAKE;
    char mensaje_prueba[] = "Test Serializacion Checkpoint 1 OK";
    uint32_t tam_payload = strlen(mensaje_prueba) + 1;

    if (enviar_paquete_seguro(socket_planificador, &codigo_test, sizeof(codigo_operacion_e)) > 0 &&
        enviar_paquete_seguro(socket_planificador, &tam_payload, sizeof(uint32_t)) > 0 &&
        enviar_paquete_seguro(socket_planificador, mensaje_prueba, tam_payload) > 0) {
        
        log_info(logger_core, "Paquete de prueba enviado con exito (%u bytes).", tam_payload);
    } else {
        log_error(logger_core, "Fallo al enviar paquete de prueba.");
    }

    

    // Conexión a Placa
    int socket_placa = conectar_a_servidor(ip_placa, puerto_placa);
    if (socket_placa >= 0) {
        char presentacion[] = "Core";
        uint32_t tam_presentacion = sizeof(presentacion);
        enviar_paquete_seguro(socket_placa, &tam_presentacion,sizeof(uint32_t));
        enviar_paquete_seguro(socket_placa, presentacion, tam_presentacion);
        log_info(logger_core, "## Conectado a Placa exitosamente");
    }

    // Prueba de envio de paquete serializado a Placa 

    if (enviar_paquete_seguro(socket_placa, &codigo_test, sizeof(codigo_operacion_e)) > 0 &&
        enviar_paquete_seguro(socket_placa, &tam_payload,sizeof(uint32_t))>0  &&
        enviar_paquete_seguro(socket_placa, mensaje_prueba, tam_payload) > 0) {
         
        log_info(logger_core, "Paquete de prueba enviado a Placa con exito (%u bytes).", tam_payload);
    }else{
        log_error(logger_core, "Fallo al enviar paquete de prueba a Placa.");
    }


    // Espera activa
    pause();

    config_destroy(config_core);
    log_destroy(logger_core);
    return EXIT_SUCCESS;
}