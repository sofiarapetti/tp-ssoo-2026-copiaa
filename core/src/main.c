#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/string.h>
#include <utils/utils.h>
#include "mmu.h"
#include "entrenamiento.h"

t_log* logger_core;
t_config* config_core;

// ---------------------------------------------------------------
// Registros
// ---------------------------------------------------------------
uint32_t* obtener_registro(registros_cpu_t* regs, char* nombre_reg) {
    if (nombre_reg == NULL) return NULL;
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

// El valor puede ser el nombre de un registro o un número
static uint32_t obtener_valor(registros_cpu_t* regs, char* token) {
    uint32_t* reg = obtener_registro(regs, token);
    if (reg != NULL) return *reg;
    return (uint32_t) strtoul(token, NULL, 10);
}

// ---------------------------------------------------------------
// FETCH
// ---------------------------------------------------------------
char* solicitar_instruccion_a_placa(int socket_placa, uint32_t jid, uint32_t pc) {
    log_info(logger_core, "## JID: %u - FETCH - Program Counter: %u", jid, pc);

    codigo_operacion_e cop = PEDIR_INSTRUCCION_A_PLACA;

    if (enviar_paquete_seguro(socket_placa, &cop, sizeof(codigo_operacion_e)) <= 0 ||
        enviar_paquete_seguro(socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
        enviar_paquete_seguro(socket_placa, &pc, sizeof(uint32_t)) <= 0) {
        log_error(logger_core, "Error al solicitar instruccion a la Placa");
        return NULL;
    }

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

// ---------------------------------------------------------------
// INIT_JOB (syscall NO bloqueante): el Core espera la respuesta y sigue
// ---------------------------------------------------------------
// Protocolo Planificador -> Core: todo mensaje empieza con un codigo_operacion_e
//   EJECUTAR_JOB       + contexto completo
//   FIN_DE_QUANTUM     (sin datos)
//   RESPUESTA_SYSCALL  + uint32_t
// Así una interrupción atrasada nunca se confunde con un contexto o una respuesta.

// Si una interrupción llega mientras esperamos otra cosa, se guarda acá
// para que el Check Interrupt la vea.
static int interrupcion_pendiente = 0;

static contexto_ejecucion_t* esperar_job(int sock) {
    codigo_operacion_e op;
    while (recibir_paquete_seguro(sock, &op, sizeof(codigo_operacion_e)) > 0) {
        if (op == EJECUTAR_JOB) {
            interrupcion_pendiente = 0;
            return recibir_contexto_por_red(sock);
        }
        // FIN_DE_QUANTUM sin Job en ejecución: interrupción atrasada, se descarta
    }
    return NULL;
}

static void esperar_respuesta_syscall(int sock) {
    codigo_operacion_e op;
    while (recibir_paquete_seguro(sock, &op, sizeof(codigo_operacion_e)) > 0) {
        if (op == FIN_DE_QUANTUM) {
            interrupcion_pendiente = 1;   // era para el Job actual: se atiende después
            continue;
        }
        if (op == RESPUESTA_SYSCALL) {
            uint32_t valor = 0;
            recibir_paquete_seguro(sock, &valor, sizeof(uint32_t));
            return;
        }
    }
}


//   Core -> Planificador: contexto con motivo SYSCALL_NO_BLOQUEANTE
//                         y parametros_de_la_syscall = "INIT_JOB <archivo>"
//   Planificador -> Core: RESPUESTA_SYSCALL + uint32_t (JID del Job creado)
static void syscall_init_job(int socket_planificador, contexto_ejecucion_t* contexto, char* archivo) {
    contexto->motivo_del_desalojo = SYSCALL_NO_BLOQUEANTE;
    snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall),
             "INIT_JOB %s", archivo);

    enviar_contexto_por_red(socket_planificador, contexto);

    esperar_respuesta_syscall(socket_planificador);

    contexto->parametros_de_la_syscall[0] = '\0';
}

// DECODE + EXECUTE
int ejecutar_instruccion(contexto_ejecucion_t* contexto, int socket_planificador, char* instruccion_raw) {
    char** tokens = string_split(instruccion_raw, " ");
    char* op = tokens[0];
    registros_cpu_t* regs = &(contexto->registros);

    char parametros_log[128] = "";
    for (int i = 1; tokens[i] != NULL; i++) {
        size_t usado = strlen(parametros_log);
        snprintf(parametros_log + usado, sizeof(parametros_log) - usado, "%s%s",
                 (i > 1) ? " " : "", tokens[i]);
    }

    log_info(logger_core, "## JID: %u - Ejecutando: %s - %s",
             contexto->id_del_job, op, parametros_log);

    int continuar = 1;

    if (strcmp(op, "NOOP") == 0) {
        regs->program_counter++;
    }
    else if (strcmp(op, "SET") == 0) {
        uint32_t* reg = obtener_registro(regs, tokens[1]);
        uint32_t valor = obtener_valor(regs, tokens[2]);
        if (reg != NULL) *reg = valor;
        regs->program_counter++;
    }
    else if (strcmp(op, "SUM") == 0) {
        uint32_t* reg = obtener_registro(regs, tokens[1]);
        uint32_t valor = obtener_valor(regs, tokens[2]);
        if (reg != NULL) *reg += valor;
        regs->program_counter++;
    }
    else if (strcmp(op, "SUB") == 0) {
        uint32_t* reg = obtener_registro(regs, tokens[1]);
        uint32_t valor = obtener_valor(regs, tokens[2]);
        if (reg != NULL) *reg -= valor;
        regs->program_counter++;
    }
    else if (strcmp(op, "JNZ") == 0) {
        uint32_t* reg = obtener_registro(regs, tokens[1]);
        uint32_t destino = (uint32_t) strtoul(tokens[2], NULL, 10);
        if (reg != NULL && *reg != 0) {
            regs->program_counter = destino;   // PC modificado: no se suma 1
        } else {
            regs->program_counter++;
        }
    }
    else if (strcmp(op, "FORWARD") == 0 || strcmp(op, "BACKWARD") == 0 || strcmp(op, "UPDATE") == 0) {
        // Usa la MMU. Si hay Page Fault devuelve 0 y deja el contexto listo para devolverse.
        continuar = ejecutar_entrenamiento(contexto, tokens);
    }
    else if (strcmp(op, "INIT_JOB") == 0) {
        regs->program_counter++;
        syscall_init_job(socket_planificador, contexto, tokens[1]);
        // No bloquea: el Job sigue ejecutando en este Core
    }
    else if (strcmp(op, "EXIT") == 0) {
        regs->program_counter++;
        contexto->motivo_del_desalojo = SYSCALL_BLOQUEANTE;
        snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall), "EXIT");
        continuar = 0;
    }
    else {
        // Resto de las syscalls (todavía no implementadas en el Planificador)
        regs->program_counter++;
        contexto->motivo_del_desalojo = SYSCALL_BLOQUEANTE;
        snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall), "%s", op);
        continuar = 0;
    }

    string_array_destroy(tokens);
    return continuar;
}

static int hay_interrupcion(int socket_planificador) {
    if (interrupcion_pendiente) {
        interrupcion_pendiente = 0;
        return 1;
    }
    codigo_operacion_e cod;
    ssize_t n = recv(socket_planificador, &cod, sizeof(codigo_operacion_e), MSG_DONTWAIT | MSG_PEEK);
    if (n == (ssize_t) sizeof(codigo_operacion_e) && cod == FIN_DE_QUANTUM) {
        recv(socket_planificador, &cod, sizeof(codigo_operacion_e), MSG_WAITALL); // consumir
        return 1;
    }
    return 0;
}


// CICLO DE INSTRUCCIÓN

void ejecutar_ciclo_de_instruccion(int socket_planificador, int socket_placa) {
    while (1) {
        log_info(logger_core, "Esperando contexto de ejecucion desde el Planificador...");

        contexto_ejecucion_t* contexto = esperar_job(socket_planificador);
        if (contexto == NULL) {
            log_error(logger_core, "Planificador desconectado o error en recepcion de contexto.");
            break;
        }

        int continuar = 1;
        while (continuar) {
            // FETCH
            char* instruccion = solicitar_instruccion_a_placa(
                socket_placa, contexto->id_del_job, contexto->registros.program_counter);
            if (instruccion == NULL) {
                log_error(logger_core, "Error en Fetch. Se finaliza el Job.");
                // El Planificador solo entiende SYSCALL_BLOQUEANTE y FIN_DE_QUANTUM
                contexto->motivo_del_desalojo = SYSCALL_BLOQUEANTE;
                snprintf(contexto->parametros_de_la_syscall,
                         sizeof(contexto->parametros_de_la_syscall), "EXIT");
                break;
            }

            // DECODE + EXECUTE
            continuar = ejecutar_instruccion(contexto, socket_planificador, instruccion);
            free(instruccion);

            // CHECK INTERRUPT (solo si el Job sigue en este Core)
            if (continuar && hay_interrupcion(socket_planificador)) {
                log_info(logger_core, "## Interrupción recibida");
                contexto->motivo_del_desalojo = FIN_DE_QUANTUM;
                contexto->parametros_de_la_syscall[0] = '\0';
                continuar = 0;
            }
        }

        enviar_contexto_por_red(socket_planificador, contexto);
        free(contexto);
    }
}


// MAIN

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

    char presentacion[] = "Core";
    uint32_t tam_presentacion = sizeof(presentacion);

    // Conexión al Planificador
    int socket_planificador = conectar_a_servidor(ip_planificador, puerto_planificador);
    if (socket_planificador < 0) {
        log_error(logger_core, "Error al conectar con el Planificador");
        config_destroy(config_core);
        log_destroy(logger_core);
        return EXIT_FAILURE;
    }
    enviar_paquete_seguro(socket_planificador, &tam_presentacion, sizeof(uint32_t));
    enviar_paquete_seguro(socket_planificador, presentacion, tam_presentacion);
    log_info(logger_core, "## Conectado a Planificador exitosamente");

    // Conexión a la Placa
    int socket_placa = conectar_a_servidor(ip_placa, puerto_placa);
    if (socket_placa < 0) {
        log_error(logger_core, "Error al conectar con la Placa");
        close(socket_planificador);
        config_destroy(config_core);
        log_destroy(logger_core);
        return EXIT_FAILURE;
    }
    enviar_paquete_seguro(socket_placa, &tam_presentacion, sizeof(uint32_t));
    enviar_paquete_seguro(socket_placa, presentacion, tam_presentacion);
    log_info(logger_core, "## Conectado a Placa exitosamente");

    if (mmu_inicializar(socket_placa) < 0) {
        log_error(logger_core, "No se pudo obtener el tamaño de página de la Placa");
        return EXIT_FAILURE;
    }

    ejecutar_ciclo_de_instruccion(socket_planificador, socket_placa);

    close(socket_planificador);
    close(socket_placa);
    config_destroy(config_core);
    log_destroy(logger_core);
    return EXIT_SUCCESS;
}