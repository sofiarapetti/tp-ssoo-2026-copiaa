#define _POSIX_C_SOURCE 200809L

#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <time.h>

#include "utils.h"

int iniciar_servidor_escucha(char* puerto_a_escuchar) {
    int mi_socket_servidor;
    struct addrinfo configuracion_red, *info_servidor;
    
    memset(&configuracion_red, 0, sizeof(configuracion_red));
    configuracion_red.ai_family = AF_UNSPEC;
    configuracion_red.ai_socktype = SOCK_STREAM;
    configuracion_red.ai_flags = AI_PASSIVE;
    
    getaddrinfo(NULL, puerto_a_escuchar, &configuracion_red, &info_servidor);
    mi_socket_servidor = socket(info_servidor->ai_family, info_servidor->ai_socktype, info_servidor->ai_protocol);

    int reutilizar_puerto = 1;
    setsockopt(mi_socket_servidor, SOL_SOCKET, SO_REUSEADDR, &reutilizar_puerto, sizeof(reutilizar_puerto));
    
    bind(mi_socket_servidor, info_servidor->ai_addr, info_servidor->ai_addrlen);
    listen(mi_socket_servidor, SOMAXCONN);
    
    freeaddrinfo(info_servidor);
    return mi_socket_servidor;
}

int conectar_a_servidor(char* ip_destino, char* puerto_destino) {
    struct addrinfo configuracion_red, *info_servidor;
    
    memset(&configuracion_red, 0, sizeof(configuracion_red));
    configuracion_red.ai_family = AF_UNSPEC;
    configuracion_red.ai_socktype = SOCK_STREAM;
    
    getaddrinfo(ip_destino, puerto_destino, &configuracion_red, &info_servidor);
    int mi_socket_cliente = socket(info_servidor->ai_family, info_servidor->ai_socktype, info_servidor->ai_protocol);
    
    connect(mi_socket_cliente, info_servidor->ai_addr, info_servidor->ai_addrlen);
    freeaddrinfo(info_servidor);
    
    return mi_socket_cliente;
}

//envia byte x byte
int enviar_paquete_seguro(int socket_destino, void* paquete, size_t tamanio_paquete) {
    size_t total_enviado = 0;
    while(total_enviado < tamanio_paquete) {
        ssize_t bytes_enviados_ahora = send(socket_destino, paquete + total_enviado, tamanio_paquete - total_enviado, 0);
        if (bytes_enviados_ahora <= 0) return -1; //desconectado
        total_enviado += bytes_enviados_ahora;
    }
    return 1;
}

//lee hasta llenar
int recibir_paquete_seguro(int socket_origen, void* buffer_destino, size_t tamanio_paquete) {
    size_t total_recibido = 0;
    while(total_recibido < tamanio_paquete) {
        ssize_t bytes_recibidos_ahora = recv(socket_origen, buffer_destino + total_recibido, tamanio_paquete - total_recibido, 0);
        if (bytes_recibidos_ahora <= 0) return -1; //desconectado
        total_recibido += bytes_recibidos_ahora;
    }
    return 1;
}

//emoaqueta y mnda
void enviar_contexto_por_red(int socket_destino, contexto_ejecucion_t* contexto_a_enviar) {
    size_t tamanio_total = sizeof(uint32_t) + sizeof(registros_cpu_t) + sizeof(codigo_operacion_e) + 256;
    void* paquete_serializado = malloc(tamanio_total);
    int desplazamiento = 0;
    
    memcpy(paquete_serializado + desplazamiento, &(contexto_a_enviar->id_del_job), sizeof(uint32_t));
    desplazamiento += sizeof(uint32_t);
    
    memcpy(paquete_serializado + desplazamiento, &(contexto_a_enviar->registros), sizeof(registros_cpu_t));
    desplazamiento += sizeof(registros_cpu_t);
    
    memcpy(paquete_serializado + desplazamiento, &(contexto_a_enviar->motivo_del_desalojo), sizeof(codigo_operacion_e));
    desplazamiento += sizeof(codigo_operacion_e);
    
    memcpy(paquete_serializado + desplazamiento, contexto_a_enviar->parametros_de_la_syscall, 256);
    
    enviar_paquete_seguro(socket_destino, paquete_serializado, tamanio_total);
    free(paquete_serializado);
}

//recibe y arma de nuevo
contexto_ejecucion_t* recibir_contexto_por_red(int socket_origen) {
    contexto_ejecucion_t* contexto_recibido = malloc(sizeof(contexto_ejecucion_t));
    size_t tamanio_total = sizeof(uint32_t) + sizeof(registros_cpu_t) + sizeof(codigo_operacion_e) + 256;
    void* paquete_crudo = malloc(tamanio_total);
    
    if (recibir_paquete_seguro(socket_origen, paquete_crudo, tamanio_total) <= 0) {
        free(paquete_crudo);
        free(contexto_recibido);
        return NULL;
    }
    
    int desplazamiento = 0;
    
    memcpy(&(contexto_recibido->id_del_job), paquete_crudo + desplazamiento, sizeof(uint32_t));
    desplazamiento += sizeof(uint32_t);
    
    memcpy(&(contexto_recibido->registros), paquete_crudo + desplazamiento, sizeof(registros_cpu_t));
    desplazamiento += sizeof(registros_cpu_t);
    
    memcpy(&(contexto_recibido->motivo_del_desalojo), paquete_crudo + desplazamiento, sizeof(codigo_operacion_e));
    desplazamiento += sizeof(codigo_operacion_e);
    
    memcpy(contexto_recibido->parametros_de_la_syscall, paquete_crudo + desplazamiento, 256);
    
    free(paquete_crudo);
    return contexto_recibido;
}

// tiempo (depende del programa, no de la hora del dia)
double obtener_tiempo_actual(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}