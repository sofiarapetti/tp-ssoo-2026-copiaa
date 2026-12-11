#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <semaphore.h>
#include <commons/string.h>
#include "servicios.h"
#include "planificador.h"

#define CANT_SERVICIOS 3

typedef struct {
    t_job* job;
    char* parametro; 
    t_list* pares;
} peticion_servicio_t;

typedef struct {
    char* nombre_syscall;
    char* nombre_servicio;
    t_list* cola_espera;
    pthread_mutex_t mutex_cola;
    sem_t sem_peticiones; 
    void (*atender)(peticion_servicio_t*);
} servicio_t;

static servicio_t servicios[CANT_SERVICIOS];

static uint32_t sumar_tamanios(t_list* pares) {
    uint32_t total = 0;
    for (int i = 0; i < list_size(pares); i++) {
        par_memoria_t* par = list_get(pares, i);
        total += par->tamanio;
    }
    return total;
}

// ---------- LOADER ----------
static void atender_loader(peticion_servicio_t* peticion) {
    usleep(g_retardo_loader * 1000);

    if (peticion->parametro == NULL) return;
    char* path = string_from_format("%s/%s", g_path_datos, peticion->parametro);
    FILE* archivo = fopen(path, "rb");
    if (archivo == NULL) {
        log_error(logger_planificador, "## (%u) - Loader no pudo abrir el archivo: %s", peticion->job->jid, path);
        free(path);
        return;
    }
    free(path);

    for (int i = 0; i < list_size(peticion->pares); i++) {
        par_memoria_t* par = list_get(peticion->pares, i);
        void* contenido = calloc(1, par->tamanio);
        fread(contenido, 1, par->tamanio, archivo);
        if (placa_escribir_memoria(peticion->job->jid, par->direccion_fisica, contenido, par->tamanio) < 0) {
            log_error(logger_planificador, "## (%u) - Loader falló al escribir en memoria", peticion->job->jid);
            free(contenido);
            break;
        }
        free(contenido);
    }
    fclose(archivo);
}

// ---------- LABELER ----------
static void atender_labeler(peticion_servicio_t* peticion) {
    uint32_t total = sumar_tamanios(peticion->pares);
    if (total == 0) return;

    log_info(logger_planificador, "## (%u) - Ingrese %u caracteres:", peticion->job->jid, total);

    char* ingreso = calloc(1, total + 1);
    if (fgets(ingreso, total + 1, stdin) != NULL) {
        char* salto = strchr(ingreso, '\n');
        if (salto != NULL) {
            *salto = '\0';
        } else {
            int c;
            while ((c = getchar()) != '\n' && c != EOF);
        }
    }

    uint32_t desplazamiento = 0;
    for (int i = 0; i < list_size(peticion->pares); i++) {
        par_memoria_t* par = list_get(peticion->pares, i);
        if (placa_escribir_memoria(peticion->job->jid, par->direccion_fisica, ingreso + desplazamiento, par->tamanio) < 0) {
            log_error(logger_planificador, "## (%u) - Labeler falló al escribir en memoria", peticion->job->jid);
            break;
        }
        desplazamiento += par->tamanio;
    }
    free(ingreso);
}

// ---------- LOGGER ----------
static void atender_logger(peticion_servicio_t* peticion) {
    uint32_t total = sumar_tamanios(peticion->pares);
    char* hexa = calloc(1, total * 2 + 1);

    uint32_t desplazamiento = 0;
    for (int i = 0; i < list_size(peticion->pares); i++) {
        par_memoria_t* par = list_get(peticion->pares, i);
        unsigned char* contenido = placa_leer_memoria(peticion->job->jid, par->direccion_fisica, par->tamanio);
        if (contenido == NULL) {
            log_error(logger_planificador, "## (%u) - Logger no pudo leer la memoria", peticion->job->jid);
            break;
        }
        for (uint32_t b = 0; b < par->tamanio; b++) {
            sprintf(hexa + (desplazamiento + b) * 2, "%02X", contenido[b]);
        }
        desplazamiento += par->tamanio;
        free(contenido);
    }

    FILE* reporte = fopen(g_path_reportes, "a");
    if (reporte != NULL) {
        fprintf(reporte, "## (%u) - %s\n", peticion->job->jid, hexa);
        fclose(reporte);
    } else {
        log_error(logger_planificador, "## (%u) - Logger no pudo abrir el archivo de reportes: %s", peticion->job->jid, g_path_reportes);
    }
    free(hexa);
}

// ---------- HILO GENERICO ----------
static void liberar_peticion(peticion_servicio_t* peticion) {
    free(peticion->parametro);
    list_destroy_and_destroy_elements(peticion->pares, free);
    free(peticion);
}

static void* hilo_servicio(void* arg) {
    servicio_t* servicio = (servicio_t*) arg;

    while (1) {
        sem_wait(&servicio->sem_peticiones);

        pthread_mutex_lock(&servicio->mutex_cola);
        peticion_servicio_t* peticion = list_remove(servicio->cola_espera, 0);
        pthread_mutex_unlock(&servicio->mutex_cola);

        log_info(logger_planificador, "## (%u) inicia %s", peticion->job->jid, servicio->nombre_servicio);
        servicio->atender(peticion);

        placa_deslockear_paginas(peticion->job->jid);

        log_info(logger_planificador, "## (%u) finalizó %s y pasa a READY", peticion->job->jid, servicio->nombre_servicio);
        planificador_desbloquear_job(peticion->job);

        liberar_peticion(peticion);
    }
    return NULL;
}

static void iniciar_servicio(servicio_t* servicio, char* syscall, char* nombre, void (*atender)(peticion_servicio_t*)) {
    servicio->nombre_syscall = syscall;
    servicio->nombre_servicio = nombre;
    servicio->cola_espera = list_create();
    servicio->atender = atender;
    pthread_mutex_init(&servicio->mutex_cola, NULL);
    sem_init(&servicio->sem_peticiones, 0, 0);

    pthread_t hilo;
    pthread_create(&hilo, NULL, hilo_servicio, servicio);
    pthread_detach(hilo);
}

void servicios_inicializar(void) {
    iniciar_servicio(&servicios[0], "LOAD_BATCH", "LOADER", atender_loader);
    iniciar_servicio(&servicios[1], "LABEL", "LABELER", atender_labeler);
    iniciar_servicio(&servicios[2], "REPORT", "LOGGER", atender_logger);
}

static servicio_t* buscar_servicio(char* nombre_syscall) {
    for (int i = 0; i < CANT_SERVICIOS; i++) {
        if (strcmp(servicios[i].nombre_syscall, nombre_syscall) == 0) return &servicios[i];
    }
    return NULL;
}

int servicios_es_servicio(char* nombre_syscall) {
    return buscar_servicio(nombre_syscall) != NULL;
}

void servicios_encolar(char* nombre_syscall, t_job* job, char* parametro, t_list* pares) {
    servicio_t* servicio = buscar_servicio(nombre_syscall);

    peticion_servicio_t* peticion = malloc(sizeof(peticion_servicio_t));
    peticion->job = job;
    peticion->parametro = parametro ? strdup(parametro) : NULL;
    peticion->pares = pares;

    pthread_mutex_lock(&servicio->mutex_cola);
    list_add(servicio->cola_espera, peticion);
    pthread_mutex_unlock(&servicio->mutex_cola);
    sem_post(&servicio->sem_peticiones);
}