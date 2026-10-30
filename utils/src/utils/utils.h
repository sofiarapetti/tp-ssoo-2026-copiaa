#ifndef UTILS_H_
#define UTILS_H_

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <netdb.h>
#include <commons/log.h>
#include <commons/config.h>

//qué me pide le otro modulo
typedef enum {
    MENSAJE_HANDSHAKE = 1,
    ENVIAR_NUEVO_JOB,
    SYSCALL_BLOQUEANTE,
    ERROR_PAGE_FAULT,
    FIN_DE_QUANTUM,
    PEDIR_INSTRUCCION_A_PLACA,
    PEDIR_MARCO_A_PLACA,
    LEER_DE_MEMORIA,
    ESCRIBIR_EN_MEMORIA,
    LIBERAR_PAGINAS,
    SYSCALL_NO_BLOQUEANTE,
    EJECUTAR_JOB,
    RESPUESTA_SYSCALL,
    ASIGNAR_ESPACIO,
    LIBERAR_ESPACIO,
    CARGAR_PAGINA,
    DESLOCKEAR_PAGINAS,
    FINALIZAR_JOB
} codigo_operacion_e;

#define RESPUESTA_ERROR_PLACA 0xFFFFFFFF

//regs de cpu
typedef struct {
    uint32_t program_counter;
    uint32_t registro_p0, registro_p1, registro_p2, registro_p3, registro_p4, registro_p5;
    uint32_t registro_ax, registro_bx, registro_cx, registro_dx;
    uint32_t registro_e1, registro_e2, registro_e3;
} registros_cpu_t;

//paquete qe madnamos
typedef struct {
    uint32_t id_del_job;
    registros_cpu_t registros;
    codigo_operacion_e motivo_del_desalojo;
    char parametros_de_la_syscall[256]; 
} contexto_ejecucion_t;


int iniciar_servidor_escucha(char* puerto_a_escuchar);
int conectar_a_servidor(char* ip_destino, char* puerto_destino);
int enviar_paquete_seguro(int socket_destino, void* paquete, size_t tamanio_paquete);
int recibir_paquete_seguro(int socket_origen, void* buffer_destino, size_t tamanio_paquete);
void enviar_contexto_por_red(int socket_destino, contexto_ejecucion_t* contexto_a_enviar);
contexto_ejecucion_t* recibir_contexto_por_red(int socket_origen);

double obtener_tiempo_actual(void);

#endif