#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/collections/list.h>
#include <utils/utils.h>

typedef struct {
    uint32_t jid;
    char** instrucciones;
    int cantidad;
} t_job_placa;

t_log* logger_placa;
t_config* config_placa;
t_list* jobs_placa;
pthread_mutex_t mutex_jobs = PTHREAD_MUTEX_INITIALIZER;
char* path_instrucciones = NULL;

// Lee el archivo de pseudocódigo y guarda una instrucción por línea
static t_job_placa* cargar_job(uint32_t jid, const char* path_completo) {
    FILE* f = fopen(path_completo, "r");
    if (f == NULL) {
        log_error(logger_placa, "No se pudo abrir el script: %s", path_completo);
        return NULL;
    }

    t_job_placa* job = malloc(sizeof(t_job_placa));
    job->jid = jid;
    job->instrucciones = NULL;
    job->cantidad = 0;

    char* linea = NULL;
    size_t cap = 0;
    while (getline(&linea, &cap, f) != -1) {
        linea[strcspn(linea, "\r\n")] = '\0';
        if (linea[0] == '\0') continue; // ignora líneas vacías
        job->instrucciones = realloc(job->instrucciones, sizeof(char*) * (job->cantidad + 1));
        job->instrucciones[job->cantidad++] = strdup(linea);
    }
    free(linea);
    fclose(f);
    return job;
}

static void crear_job(int socket_cliente) {
    uint32_t jid = 0, tam_path = 0;
    if (recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t)) <= 0) return;
    if (recibir_paquete_seguro(socket_cliente, &tam_path, sizeof(uint32_t)) <= 0) return;

    char* path = malloc(tam_path + 1);
    if (recibir_paquete_seguro(socket_cliente, path, tam_path) <= 0) {
        free(path);
        return;
    }
    path[tam_path] = '\0';

    // Path absoluto (Job inicial): se usa tal cual.
    // Path relativo (INIT_JOB): se busca en PATH_INSTRUCCIONES.
    char path_completo[512];
    if (path[0] == '/') {
        snprintf(path_completo, sizeof(path_completo), "%s", path);
    } else {
        snprintf(path_completo, sizeof(path_completo), "%s/%s", path_instrucciones, path);
    }

    t_job_placa* job = cargar_job(jid, path_completo);
    uint32_t ack = 0;
    if (job != NULL) {
        pthread_mutex_lock(&mutex_jobs);
        list_add(jobs_placa, job);
        pthread_mutex_unlock(&mutex_jobs);
        log_info(logger_placa, "## JID: %u - Job Creado", jid);
        ack = 1;
    }
    free(path);
    enviar_paquete_seguro(socket_cliente, &ack, sizeof(uint32_t));
}

static void fetch_instruccion(int socket_cliente) {
    uint32_t jid = 0, pc = 0;
    if (recibir_paquete_seguro(socket_cliente, &jid, sizeof(uint32_t)) <= 0) return;
    if (recibir_paquete_seguro(socket_cliente, &pc, sizeof(uint32_t)) <= 0) return;

    char* instruccion = NULL;
    pthread_mutex_lock(&mutex_jobs);
    for (int i = 0; i < list_size(jobs_placa); i++) {
        t_job_placa* j = list_get(jobs_placa, i);
        if (j->jid == jid && pc < (uint32_t) j->cantidad) {
            instruccion = strdup(j->instrucciones[pc]);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_jobs);

    if (instruccion == NULL) {
        log_error(logger_placa, "## JID: %u - No existe la instrucción %u, se responde EXIT", jid, pc);
        instruccion = strdup("EXIT");
    }

    log_info(logger_placa, "## JID: %u - Obtener instrucción: %u - Instrucción: %s", jid, pc, instruccion);

    uint32_t tam = strlen(instruccion);
    enviar_paquete_seguro(socket_cliente, &tam, sizeof(uint32_t));
    enviar_paquete_seguro(socket_cliente, instruccion, tam);
    free(instruccion);
}

void* atender_cliente_placa(void* socket_cliente_ptr) {
    int socket_cliente = *(int*)socket_cliente_ptr;
    free(socket_cliente_ptr);

    // Handshake
    uint32_t tam_nombre = 0;
    if (recibir_paquete_seguro(socket_cliente, &tam_nombre, sizeof(uint32_t)) > 0) {
        char* nombre_modulo = malloc(tam_nombre + 1);
        if (recibir_paquete_seguro(socket_cliente, nombre_modulo, tam_nombre) > 0) {
            nombre_modulo[tam_nombre] = '\0';
            log_info(logger_placa, "## Módulo: %s", nombre_modulo);
        }
        free(nombre_modulo);
    }

    // Loop de operaciones
    codigo_operacion_e codigo_op;
    while (recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) > 0) {
        switch (codigo_op) {
            case ENVIAR_NUEVO_JOB:
                crear_job(socket_cliente);
                break;
            case PEDIR_INSTRUCCION_A_PLACA:
                fetch_instruccion(socket_cliente);
                break;
            default:
                log_warning(logger_placa, "Operación no implementada todavía: %d", codigo_op);
                break;
        }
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

    path_instrucciones = strdup(config_get_string_value(config_placa, "PATH_INSTRUCCIONES"));
    jobs_placa = list_create();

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

    return EXIT_SUCCESS;
}