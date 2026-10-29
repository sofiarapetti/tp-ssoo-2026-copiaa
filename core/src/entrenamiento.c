#include <stdio.h>
#include <string.h>
#include "entrenamiento.h"
#include "mmu.h"

uint32_t* obtener_registro(registros_cpu_t* regs, char* nombre_reg);  // main.c

int ejecutar_entrenamiento(contexto_ejecucion_t* contexto, char** tokens) {
    registros_cpu_t* r = &contexto->registros;
    uint32_t jid = contexto->id_del_job;
    char* op = tokens[0];

    // E1, E2, E3 se corresponden con los 3 primeros parámetros de la instrucción
    uint32_t* e[3] = { &r->registro_e1, &r->registro_e2, &r->registro_e3 };
    int lee[3], escribe[3];
    uint32_t* acumulador = NULL;

    if (strcmp(op, "FORWARD") == 0 || strcmp(op, "BACKWARD") == 0) {
        // E1 (pesos) y E2 (entrada/activaciones) se leen; E3 (salida/gradientes) se escribe
        lee[0] = 1;    lee[1] = 1;    lee[2] = 0;
        escribe[0] = 0; escribe[1] = 0; escribe[2] = 1;
        acumulador = obtener_registro(r, tokens[4]);
    } else { // UPDATE
        // E1, E2, E3 se leen; E2 y E3 se modifican
        lee[0] = 1;    lee[1] = 1;    lee[2] = 1;
        escribe[0] = 0; escribe[1] = 1; escribe[2] = 1;
    }

    // 1) TRADUCIR TODO ANTES DE TOCAR MEMORIA O REGISTROS
    t_traduccion* tr[3] = { NULL, NULL, NULL };
    int page_fault = 0;
    uint32_t pagina_fallida = 0;

    for (int i = 0; i < 3 && !page_fault; i++) {
        uint32_t* reg_dir = obtener_registro(r, tokens[i + 1]);   // P0..P5
        tr[i] = mmu_traducir(jid, *reg_dir, sizeof(uint32_t));
        if (tr[i]->page_fault) {
            page_fault = 1;
            pagina_fallida = tr[i]->pagina_fallida;
        }
    }

    if (page_fault) {
        // Las páginas que ya se habían obtenido quedaron lockeadas: se liberan
        mmu_liberar_paginas(jid);
        for (int i = 0; i < 3; i++) mmu_destruir_traduccion(tr[i]);

        // PC NO se actualiza: la instrucción se reejecuta cuando la página esté cargada
        contexto->motivo_del_desalojo = ERROR_PAGE_FAULT;
        snprintf(contexto->parametros_de_la_syscall,
                 sizeof(contexto->parametros_de_la_syscall), "%u", pagina_fallida);
        return 0;
    }

    // 2) LEER solo los operandos que la instrucción consume
    for (int i = 0; i < 3; i++)
        if (lee[i]) mmu_leer(jid, tr[i], e[i]);

    // 3) EJECUTAR (aritmética sobre uint32_t)
    if (strcmp(op, "FORWARD") == 0) {
        *acumulador = *acumulador + (*e[0]) * (*e[1]);
        *e[2] = *acumulador;
    } else if (strcmp(op, "BACKWARD") == 0) {
        *acumulador = *acumulador - (*e[0]) * (*e[1]);
        *e[2] = *acumulador;
    } else { // UPDATE
        *e[1] = (*e[1] + *e[0]) / 2;
        *e[2] = *e[2] - *e[1];
    }

    // 4) ESCRIBIR solo los registros de entrenamiento modificados
    for (int i = 0; i < 3; i++)
        if (escribe[i]) mmu_escribir(jid, tr[i], e[i]);

    // 5) Fin de instrucción: deslockear páginas
    mmu_liberar_paginas(jid);
    for (int i = 0; i < 3; i++) mmu_destruir_traduccion(tr[i]);

    r->program_counter++;
    return 1;
}