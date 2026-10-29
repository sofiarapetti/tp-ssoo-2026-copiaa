#include <stdlib.h>
#include <string.h>
#include <commons/log.h>
#include "mmu.h"

extern t_log* logger_core;

static int g_socket_placa = -1;
static uint32_t g_tam_pagina = 0;

// ---------------------------------------------------------------
// Inicialización: el Core no tiene TAM_PAGINA en su config,
// así que se lo pregunta a la Placa (única fuente de verdad)
// ---------------------------------------------------------------
int mmu_inicializar(int socket_placa) {
    g_socket_placa = socket_placa;

    codigo_operacion_e cop = PEDIR_TAM_PAGINA;
    if (enviar_paquete_seguro(socket_placa, &cop, sizeof(cop)) <= 0) return -1;
    if (recibir_paquete_seguro(socket_placa, &g_tam_pagina, sizeof(uint32_t)) <= 0) return -1;

    return g_tam_pagina > 0 ? 0 : -1;
}

// ---------------------------------------------------------------
// Pide a la Placa el marco de una página.
// Devuelve MARCO_PAGE_FAULT si no está residente.
// Si está residente, la Placa la deja LOCKEADA.
// ---------------------------------------------------------------
static uint32_t pedir_marco(uint32_t jid, uint32_t nro_pagina) {
    codigo_operacion_e cop = PEDIR_MARCO_A_PLACA;
    uint32_t marco = MARCO_PAGE_FAULT;

    if (enviar_paquete_seguro(g_socket_placa, &cop, sizeof(cop)) <= 0 ||
        enviar_paquete_seguro(g_socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
        enviar_paquete_seguro(g_socket_placa, &nro_pagina, sizeof(uint32_t)) <= 0 ||
        recibir_paquete_seguro(g_socket_placa, &marco, sizeof(uint32_t)) <= 0) {
        log_error(logger_core, "Error de comunicación con la Placa al pedir marco");
        return MARCO_PAGE_FAULT;
    }
    return marco;
}

// ---------------------------------------------------------------
// MMU: dir_logica = [nro_pagina | desplazamiento]
//   nro_pagina     = floor(dir_logica / tam_pagina)
//   desplazamiento = dir_logica % tam_pagina
// Un rango que cruza páginas se parte en un segmento por página.
// ---------------------------------------------------------------
t_traduccion* mmu_traducir(uint32_t jid, uint32_t dir_logica, uint32_t tamanio) {
    t_traduccion* tr = malloc(sizeof(t_traduccion));
    tr->segmentos = list_create();
    tr->page_fault = 0;
    tr->pagina_fallida = 0;

    uint32_t restante = tamanio;
    uint32_t actual = dir_logica;

    while (restante > 0) {
        uint32_t nro_pagina = actual / g_tam_pagina;
        uint32_t desplazamiento = actual % g_tam_pagina;

        uint32_t marco = pedir_marco(jid, nro_pagina);
        if (marco == MARCO_PAGE_FAULT) {
            tr->page_fault = 1;
            tr->pagina_fallida = nro_pagina;
            log_info(logger_core, "## JID: %u - Page Fault - Página: %u", jid, nro_pagina);
            return tr;   // se corta: la instrucción se reintenta cuando la página esté cargada
        }

        uint32_t lugar_en_pagina = g_tam_pagina - desplazamiento;
        uint32_t tramo = restante < lugar_en_pagina ? restante : lugar_en_pagina;

        t_segmento_fisico* seg = malloc(sizeof(t_segmento_fisico));
        seg->dir_fisica = marco * g_tam_pagina + desplazamiento;
        seg->tamanio = tramo;
        seg->nro_pagina = nro_pagina;
        list_add(tr->segmentos, seg);

        actual += tramo;
        restante -= tramo;
    }
    return tr;
}

void mmu_destruir_traduccion(t_traduccion* tr) {
    if (tr == NULL) return;
    list_destroy_and_destroy_elements(tr->segmentos, free);
    free(tr);
}

// ---------------------------------------------------------------
// Lectura / escritura sobre direcciones físicas
// ---------------------------------------------------------------
int mmu_leer(uint32_t jid, t_traduccion* tr, void* buffer) {
    uint32_t offset_buffer = 0;

    for (int i = 0; i < list_size(tr->segmentos); i++) {
        t_segmento_fisico* seg = list_get(tr->segmentos, i);
        codigo_operacion_e cop = LEER_DE_MEMORIA;

        if (enviar_paquete_seguro(g_socket_placa, &cop, sizeof(cop)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &seg->dir_fisica, sizeof(uint32_t)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &seg->tamanio, sizeof(uint32_t)) <= 0 ||
            recibir_paquete_seguro(g_socket_placa, (char*) buffer + offset_buffer, seg->tamanio) <= 0) {
            return -1;
        }
        log_info(logger_core, "## JID: %u - Acción: Lectura - Dirección Física: %u - Tamaño: %u",
                 jid, seg->dir_fisica, seg->tamanio);
        offset_buffer += seg->tamanio;
    }
    return 0;
}

int mmu_escribir(uint32_t jid, t_traduccion* tr, void* buffer) {
    uint32_t offset_buffer = 0;

    for (int i = 0; i < list_size(tr->segmentos); i++) {
        t_segmento_fisico* seg = list_get(tr->segmentos, i);
        codigo_operacion_e cop = ESCRIBIR_EN_MEMORIA;
        uint32_t ack = 0;

        if (enviar_paquete_seguro(g_socket_placa, &cop, sizeof(cop)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &seg->dir_fisica, sizeof(uint32_t)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, &seg->tamanio, sizeof(uint32_t)) <= 0 ||
            enviar_paquete_seguro(g_socket_placa, (char*) buffer + offset_buffer, seg->tamanio) <= 0 ||
            recibir_paquete_seguro(g_socket_placa, &ack, sizeof(uint32_t)) <= 0) {
            return -1;
        }
        log_info(logger_core, "## JID: %u - Acción: Escritura - Dirección Física: %u - Tamaño: %u",
                 jid, seg->dir_fisica, seg->tamanio);
        offset_buffer += seg->tamanio;
    }
    return 0;
}

// ---------------------------------------------------------------
// Deslockeo. Se espera ACK para que, cuando el Planificador le
// pida después a la Placa cargar una página, el deslockeo ya esté hecho.
// ---------------------------------------------------------------
int mmu_liberar_paginas(uint32_t jid) {
    codigo_operacion_e cop = LIBERAR_PAGINAS;
    uint32_t ack = 0;

    if (enviar_paquete_seguro(g_socket_placa, &cop, sizeof(cop)) <= 0 ||
        enviar_paquete_seguro(g_socket_placa, &jid, sizeof(uint32_t)) <= 0 ||
        recibir_paquete_seguro(g_socket_placa, &ack, sizeof(uint32_t)) <= 0) {
        return -1;
    }
    return 0;
}