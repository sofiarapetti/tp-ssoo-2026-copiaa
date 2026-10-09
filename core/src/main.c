#include <stdio.h>
#include <stdlib.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/string.h>
#include <unistd.h>
#include <utils/utils.h>


t_log* logger_core;
t_config* config_core;

uint32_t* obtener_registro(registros_cpu_t* regs, char* nombre_reg) {
    if (strcmp(nombre_reg, "AX") == 0) return &(regs->registro_ax);
    if (strcmp(nombre_reg, "BX") == 0) return &(regs->registro_bx);
    if (strcmp(nombre_reg, "CX") == 0) return &(regs->registro_cx);
    if (strcmp(nombre_reg, "DX") == 0) return &(regs->registro_dx);
    if (strcmp(nombre_reg, "E1") == 0) return &(regs->registro_e1);
    if (strcmp(nombre_reg, "E2") == 0) return &(regs->registro_e2);
    if (strcmp(nombre_reg, "E3") == 0) return &(regs->registro_e3);
    if (strcmp(nombre_reg, "P0") == 0) return &(regs->registro_p0);
    if (strcmp(nombre_reg, "P1") == 0) return &(regs->registro_p1);
    if (strcmp(nombre_reg, "P2") == 0) return &(regs->registro_p2);
    if (strcmp(nombre_reg, "P3") == 0) return &(regs->registro_p3);
    if (strcmp(nombre_reg, "P4") == 0) return &(regs->registro_p4);
    if (strcmp(nombre_reg, "P5") == 0) return &(regs->registro_p5);
    return NULL;
}

char* solicitar_instruccion_a_placa(int socket_placa, uint32_t jid, uint32_t pc) {

    log_info(logger_core, "## JID: <%u> - FETCH - Program Counter: <%u>", jid, pc);

    codigo_operacion_e cop = PEDIR_INSTRUCCION_A_PLACA;
    
    // enviar solicitud
    if (enviar_paquete_seguro(socket_placa, &cop, sizeof(codigo_operacion_e)) <= 0 ||
        enviar_paquete_seguro(socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
        enviar_paquete_seguro(socket_placa, &pc, sizeof(uint32_t)) <= 0) {
        log_error(logger_core, "Error al solicitar instruccion a la Placa");
        return NULL;
    }

    // recibir tamaño de la instrucción
    uint32_t tam_instruccion = 0;
    if (recibir_paquete_seguro(socket_placa, &tam_instruccion, sizeof(uint32_t)) <= 0) {
        log_error(logger_core, "Error al recibir tamano de la instruccion desde Placa");
        return NULL;
    }

    char* instruccion = malloc(tam_instruccion + 1);
    if (recibir_paquete_seguro(socket_placa, instruccion, tam_instruccion) <= 0) {
        log_error(logger_core, "Error al recibir el contenido de la instruccion desde Placa");
        free(instruccion);
        return NULL;
    }
    instruccion[tam_instruccion] = '\0';

    return instruccion;
}

int ejecutar_instruccion(contexto_ejecucion_t* contexto, char* instruccion_raw) {
    // Separar por espacios
    char** tokens = string_split(instruccion_raw, " ");
    char* op = tokens[0];

    char parametros_log[128] = "";
    int i = 1;
    while (tokens[i] != NULL) {
        strcat(parametros_log, tokens[i]);
        if (tokens[i + 1] != NULL) strcat(parametros_log, " ");
        i++;
    }

    
    log_info(logger_core, "## JID: <%u> - Ejecutando: <%s> - <%s>", 
             contexto->id_del_job, op, parametros_log);

    int continuar_ejecucion = 1;

    if (strcmp(op, "NOOP") == 0) {
        contexto->registros.program_counter++;
    } 
    else if (strcmp(op, "SET") == 0) {
        uint32_t* reg = obtener_registro(&(contexto->registros), tokens[1]);
        uint32_t valor = (uint32_t) atoi(tokens[2]);
        if (reg != NULL) *reg = valor;
        contexto->registros.program_counter++;
    } 
    else if (strcmp(op, "SUM") == 0) {
        uint32_t* reg_dest = obtener_registro(&(contexto->registros), tokens[1]);
        uint32_t* reg_orig = obtener_registro(&(contexto->registros), tokens[2]);
        if (reg_dest != NULL && reg_orig != NULL) {
            *reg_dest = *reg_dest + *reg_orig;
        }
        contexto->registros.program_counter++;
    } 
    else if (strcmp(op, "SUB") == 0) {
        uint32_t* reg_dest = obtener_registro(&(contexto->registros), tokens[1]);
        uint32_t* reg_orig = obtener_registro(&(contexto->registros), tokens[2]);
        if (reg_dest != NULL && reg_orig != NULL) {
            *reg_dest = *reg_dest - *reg_orig;
        }
        contexto->registros.program_counter++;
    } 
    else if (strcmp(op, "JNZ") == 0) {
        uint32_t* reg = obtener_registro(&(contexto->registros), tokens[1]);
        uint32_t pc_destino = (uint32_t) atoi(tokens[2]);
        if (reg != NULL && *reg != 0) {
            contexto->registros.program_counter = pc_destino;
        } else {
            contexto->registros.program_counter++;
        }
    } 
    else if (strcmp(op, "EXIT") == 0) {
        contexto->registros.program_counter++;
        contexto->motivo_del_desalojo = SYSCALL_BLOQUEANTE;
        snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall), "EXIT");
        continuar_ejecucion = 0;
    } 
    else {
        // En caso de que se solicite otra Syscall no matemática
        contexto->registros.program_counter++;
        contexto->motivo_del_desalojo = SYSCALL_BLOQUEANTE;
        snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall), "%s", op);
        continuar_ejecucion = 0;
    }

    string_array_destroy(tokens);
    return continuar_ejecucion;
}

void ejecutar_ciclo_de_instruccion(int socket_planificador, int socket_placa) {
    while (1) {
        log_info(logger_core, "Esperando contexto de ejecucion desde el Planificador...");
        
        // espera recibir el contexto asignado a este Core
        contexto_ejecucion_t* contexto = recibir_contexto_por_red(socket_planificador);
        if (contexto == NULL) {
            log_error(logger_core, "Planificador desconectado o error en recepcion de contexto.");
            break;
        }

        int continuar_ejecucion = 1;

        while (continuar_ejecucion) {
            // fetch
            char* instruccion = solicitar_instruccion_a_placa(socket_placa, contexto->id_del_job, contexto->registros.program_counter);
            if (instruccion == NULL) {
                log_error(logger_core, "Error en Fetch de instruccion. Desalojando Job.");
                contexto->motivo_del_desalojo = ERROR_PAGE_FAULT;
                break;
            }

            // decode y execute
            continuar_ejecucion = ejecutar_instruccion(contexto, instruccion);
            free(instruccion);
        }

        // devuelve contexto al Planificador
        enviar_contexto_por_red(socket_planificador, contexto);
        free(contexto);
    }
}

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
    if (socket_planificador < 0) {
        log_error(logger_core, "Error al conectar con el Planificador");
        config_destroy(config_core);
        log_destroy(logger_core);
        return EXIT_FAILURE;
    }
        char presentacion[] = "Core";
        uint32_t tam_presentacion = sizeof(presentacion);
        enviar_paquete_seguro(socket_planificador, &tam_presentacion,sizeof(uint32_t));
        enviar_paquete_seguro(socket_planificador,presentacion, tam_presentacion);
        log_info(logger_core, "## Conectado a Planificador exitosamente");
    
    // Prueba de envío de paquete serializado
    /* codigo_operacion_e codigo_test = MENSAJE_HANDSHAKE;
    char mensaje_prueba[] = "Test Serializacion Checkpoint 1 OK";
    uint32_t tam_payload = strlen(mensaje_prueba) + 1;

    if (enviar_paquete_seguro(socket_planificador, &codigo_test, sizeof(codigo_operacion_e)) > 0 &&
        enviar_paquete_seguro(socket_planificador, &tam_payload, sizeof(uint32_t)) > 0 &&
        enviar_paquete_seguro(socket_planificador, mensaje_prueba, tam_payload) > 0) {
        
        log_info(logger_core, "Paquete de prueba enviado con exito (%u bytes).", tam_payload);
    } else {
        log_error(logger_core, "Fallo al enviar paquete de prueba.");
    } */


    // Conexión a Placa
    int socket_placa = conectar_a_servidor(ip_placa, puerto_placa);
    if (socket_placa < 0) {
        log_error(logger_core, "Error al conectar con la Placa");
        close(socket_planificador);
        config_destroy(config_core);
        log_destroy(logger_core);
        return EXIT_FAILURE;
    }
 
        enviar_paquete_seguro(socket_placa, &tam_presentacion,sizeof(uint32_t));
        enviar_paquete_seguro(socket_placa, presentacion, tam_presentacion);
        log_info(logger_core, "## Conectado a Placa exitosamente");
        ejecutar_ciclo_de_instruccion(socket_planificador, socket_placa);

        // Limpieza
        close(socket_planificador);
        close(socket_placa);
        config_destroy(config_core);
        log_destroy(logger_core);

        return EXIT_SUCCESS;

    // Prueba de envio de paquete serializado a Placa 
    /*
    if (enviar_paquete_seguro(socket_placa, &codigo_test, sizeof(codigo_operacion_e)) > 0 &&
        enviar_paquete_seguro(socket_placa, &tam_payload,sizeof(uint32_t))>0  &&
        enviar_paquete_seguro(socket_placa, mensaje_prueba, tam_payload) > 0) {
         
        log_info(logger_core, "Paquete de prueba enviado a Placa con exito (%u bytes).", tam_payload);
    }else{
        log_error(logger_core, "Fallo al enviar paquete de prueba a Placa.");
    } */
}