#ifndef MMU_H_
#define MMU_H_

#include <stdint.h>
#include <commons/collections/list.h>
#include <utils/utils.h>

// La Placa responde esto cuando la página no está residente
// (conviene moverlo a utils.h para que Core y Placa compartan la constante)
#ifndef MARCO_PAGE_FAULT
#define MARCO_PAGE_FAULT 0xFFFFFFFFu
#endif

// Un tramo contiguo de memoria física que cae dentro de UNA sola página
typedef struct {
    uint32_t dir_fisica;
    uint32_t tamanio;
    uint32_t nro_pagina;
} t_segmento_fisico;

// Resultado de traducir un rango lógico [dir_logica, dir_logica + tamanio)
typedef struct {
    t_list* segmentos;          // lista de t_segmento_fisico*, en orden
    int page_fault;             // 1 si alguna página no estaba residente
    uint32_t pagina_fallida;    // número de la página que faltó
} t_traduccion;

// Guarda el socket de la Placa y le pregunta el tamaño de página
int  mmu_inicializar(int socket_placa);

// Traduce un rango lógico a segmentos físicos (pide un marco por página)
t_traduccion* mmu_traducir(uint32_t jid, uint32_t dir_logica, uint32_t tamanio);
void mmu_destruir_traduccion(t_traduccion* tr);

// Lee/escribe 'tamanio' bytes recorriendo todos los segmentos de la traducción
int mmu_leer(uint32_t jid, t_traduccion* tr, void* buffer);
int mmu_escribir(uint32_t jid, t_traduccion* tr, void* buffer);

// Avisa a la Placa que deslockee todas las páginas del Job
int mmu_liberar_paginas(uint32_t jid);

#endif