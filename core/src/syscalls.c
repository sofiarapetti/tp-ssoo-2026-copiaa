#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <commons/log.h>
#include "syscalls.h"
#include "mmu.h"

extern t_log* logger_core;

uint32_t obtener_valor(registros_cpu_t* regs, char* token);
uint32_t* obtener_registro(registros_cpu_t* regs, char* nombre_reg);
uint32_t syscall_no_bloqueante(int socket_planificador, contexto_ejecucion_t* contexto, const char* texto);

// Traducción de la última syscall de memoria, a la espera de ser enviada
static t_traduccion* traduccion_pendiente = NULL;

static void devolver_con_motivo(contexto_ejecucion_t* contexto, codigo_operacion_e motivo, const char* params) {
    contexto->motivo_del_desalojo = motivo;
    snprintf(contexto->parametros_de_la_syscall, sizeof(contexto->parametros_de_la_syscall), "%s", params);
}

static int syscall_alloc(contexto_ejecucion_t* contexto, int socket_planificador, char** tokens) {
    registros_cpu_t* regs = &contexto->registros;
    uint32_t* reg_destino = obtener_registro(regs, tokens[1]);
    uint32_t tamanio = obtener_valor(regs, tokens[2]);

    regs->program_counter++;

    char texto[64];
    snprintf(texto, sizeof(texto), "ALLOC %u", tamanio);
    uint32_t dir_logica = syscall_no_bloqueante(socket_planificador, contexto, texto);

    if (dir_logica == RESPUESTA_ERROR_PLACA) {
        // Sin espacio en el Offload: el Job no puede seguir, se devuelve para finalizarlo
        log_error(logger_core, "## JID: %u - ALLOC de %u bytes sin espacio, se finaliza el Job",
                  contexto->id_del_job, tamanio);
        devolver_con_motivo(contexto, SYSCALL_BLOQUEANTE, "EXIT");
        return 0;
    }

    if (reg_destino != NULL) *reg_destino = dir_logica;
    return 1;
}


static int syscall_free(contexto_ejecucion_t* contexto, int socket_planificador, char** tokens) {
    registros_cpu_t* regs = &contexto->registros;
    uint32_t dir_logica = obtener_valor(regs, tokens[1]);

    regs->program_counter++;

    char texto[64];
    snprintf(texto, sizeof(texto), "FREE %u", dir_logica);
    syscall_no_bloqueante(socket_planificador, contexto, texto);
    return 1;
}

// El Core traduce el rango ANTES de devolver el Job. Si falta una página
// devuelve Page Fault. Si no, las páginas quedan lockeadas
// hasta que el Planificador pida el deslockeo.

static int syscall_con_memoria(contexto_ejecucion_t* contexto, char** tokens, int lleva_nombre) {
    registros_cpu_t* regs = &contexto->registros;
    char* op = tokens[0];
    char* nombre = lleva_nombre ? tokens[1] : NULL;
    int i = lleva_nombre ? 2 : 1;

    uint32_t dir_logica = obtener_valor(regs, tokens[i]);
    uint32_t tamanio = obtener_valor(regs, tokens[i + 1]);

    t_traduccion* tr = mmu_traducir(contexto->id_del_job, dir_logica, tamanio);

    if (tr->page_fault) {
        char pagina[16];
        snprintf(pagina, sizeof(pagina), "%u", tr->pagina_fallida);
        mmu_liberar_paginas(contexto->id_del_job);   // las que ya estaban lockeadas
        mmu_destruir_traduccion(tr);
        devolver_con_motivo(contexto, ERROR_PAGE_FAULT, pagina);
        return 0;   // la syscall se reintenta
    }

    regs->program_counter++;

    char params[sizeof(contexto->parametros_de_la_syscall)];
    if (nombre != NULL) snprintf(params, sizeof(params), "%s %s", op, nombre);
    else                snprintf(params, sizeof(params), "%s", op);
    devolver_con_motivo(contexto, SYSCALL_BLOQUEANTE, params);

    mmu_destruir_traduccion(traduccion_pendiente);   // por si quedó algo sin enviar
    traduccion_pendiente = tr;
    return 0;
}

static int syscall_delete_checkpoint(contexto_ejecucion_t* contexto, char** tokens) {
    contexto->registros.program_counter++;

    char params[sizeof(contexto->parametros_de_la_syscall)];
    snprintf(params, sizeof(params), "DELETE_CHECKPOINT %s", tokens[1]);
    devolver_con_motivo(contexto, SYSCALL_BLOQUEANTE, params);
    return 0;
}

int ejecutar_syscall(contexto_ejecucion_t* contexto, int socket_planificador, char** tokens) {
    char* op = tokens[0];

    if (strcmp(op, "ALLOC") == 0)             return syscall_alloc(contexto, socket_planificador, tokens);
    if (strcmp(op, "FREE") == 0)              return syscall_free(contexto, socket_planificador, tokens);
    if (strcmp(op, "LOAD_BATCH") == 0 ||
        strcmp(op, "SAVE_CHECKPOINT") == 0 ||
        strcmp(op, "LOAD_CHECKPOINT") == 0)   return syscall_con_memoria(contexto, tokens, 1);
    if (strcmp(op, "LABEL") == 0 ||
        strcmp(op, "REPORT") == 0)            return syscall_con_memoria(contexto, tokens, 0);
    if (strcmp(op, "DELETE_CHECKPOINT") == 0) return syscall_delete_checkpoint(contexto, tokens);

    log_error(logger_core, "## JID: %u - Instrucción desconocida: %s", contexto->id_del_job, op);
    contexto->registros.program_counter++;
    return 1;
}

void syscalls_enviar_payload(int socket_planificador) {
    if (traduccion_pendiente == NULL) return;

    uint32_t cantidad = list_size(traduccion_pendiente->segmentos);
    size_t bytes = sizeof(uint32_t) * (1 + 2 * (size_t) cantidad);
    uint32_t* buffer = malloc(bytes);

    buffer[0] = cantidad;
    for (uint32_t i = 0; i < cantidad; i++) {
        t_segmento_fisico* seg = list_get(traduccion_pendiente->segmentos, i);
        buffer[1 + 2 * i] = seg->dir_fisica;
        buffer[2 + 2 * i] = seg->tamanio;
    }

    enviar_paquete_seguro(socket_planificador, buffer, bytes);
    free(buffer);

    mmu_destruir_traduccion(traduccion_pendiente);
    traduccion_pendiente = NULL;
}