#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/config.h>
#include <utils/utils.h>
#include "filesystem.h"
#include "bloques.h"
#include <sys/stat.h>
#include "consola.h"
#include "journal.h"
#include <unistd.h>

t_log* logger_storage;
t_config* config_storage;

char path_storage[256];
char path_journal[256];
int retardo_acceso_bloque;
int retardo_commit;
int cant_bloques;
int tam_bloque;
int cant_bloques_directorio;


void* atender_cliente_storage(void* socket_cliente_ptr) {
    int socket_cliente = *(int*)socket_cliente_ptr;
    free(socket_cliente_ptr);

   uint32_t tam_nombre = 0;
   if (recibir_paquete_seguro(socket_cliente, &tam_nombre, sizeof(uint32_t)) > 0){
        char* nombre_modulo = malloc(tam_nombre);
        if(recibir_paquete_seguro(socket_cliente, nombre_modulo, tam_nombre) > 0){
            log_info(logger_storage, "## Módulo: %s", nombre_modulo);

        }
        free(nombre_modulo);
   }

    codigo_operacion_e codigo_op;
    while (recibir_paquete_seguro(socket_cliente, &codigo_op, sizeof(codigo_operacion_e)) > 0) {


        if(codigo_op == ELIMINAR_CHECKPOINT){
            char nombre_buscado[23];
            recibir_paquete_seguro(socket_cliente, nombre_buscado, sizeof(nombre_buscado)); 

            log_info(logger_storage, "## Solicitud Eliminacion Checkpoint: %s", nombre_buscado);

            t_superbloque superbloque = leer_superbloque(path_storage, logger_storage);
            uint32_t cant_entradas =(superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio* directorio = leer_directorio(path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, logger_storage);
            
            int indice_existente = -1;
            if(directorio != NULL){
                for(uint32_t i = 0; i < cant_entradas; i++){
                    if(directorio [i].estado == 1 && strcmp(directorio[i].nombre, nombre_buscado) == 0){
                        indice_existente = i;
                        break;
                    }               
                }               
            }

            uint32_t resultado;

            if(indice_existente == -1){
                resultado = 1;
                log_info(logger_storage, "## ERROR - Checkpoint inexistente al intentar eliminar: %s", nombre_buscado); // no existe el checkpoint
            }else{
                uint32_t tamanio_eliminado = directorio [indice_existente].tamanio;

                uint32_t bloques_a_liberar[superbloque.cant_bloques];
                uint32_t cant_bloques_a_liberar = 0;

                uint32_t bloque_actual = directorio[indice_existente].primer_bloque;

                while(bloque_actual != FIN_DE_CADENA){
                    bloques_a_liberar[cant_bloques_a_liberar] = bloque_actual;
                    cant_bloques_a_liberar++;
                    bloque_actual = leer_entrada_fat(path_storage, bloque_actual, superbloque.tam_bloque, logger_storage);
                }

                t_entrada_directorio entrada_vacia;
                memset(&entrada_vacia, 0, sizeof(t_entrada_directorio));

                uint32_t id_asiento = iniciar_asiento(path_journal, logger_storage);

                for(uint32_t i = 0; i < cant_bloques_a_liberar; i++){
                    registrar_mod_fat(path_journal, id_asiento, bloques_a_liberar[i], BLOQUE_LIBRE, logger_storage);
                }

                registrar_mod_directorio(path_journal, id_asiento, indice_existente,entrada_vacia, logger_storage);

                marcar_commit(path_journal, id_asiento, logger_storage);

                for(uint32_t i = 0; i < cant_bloques_a_liberar; i++){
                    escribir_entrada_fat(path_storage, bloques_a_liberar[i], BLOQUE_LIBRE, superbloque.tam_bloque, logger_storage);
                }

                escribir_entrada_directorio(path_storage, indice_existente, entrada_vacia, superbloque.cant_bloques, superbloque.tam_bloque, logger_storage);

                marcar_applied(path_journal, id_asiento, logger_storage);

                log_info(logger_storage, "## Eliminacion Checkpoint: %s - Tamaño: %u completada", nombre_buscado, tamanio_eliminado);

                resultado = 0; // eliminado ok
            }

            if(directorio != NULL){
                free(directorio);
            }

            enviar_paquete_seguro(socket_cliente, &resultado, sizeof(uint32_t));          
        }
        
        if(codigo_op == CARGAR_CHECKPOINT){
            char nombre_buscado[23];
            recibir_paquete_seguro(socket_cliente, nombre_buscado, sizeof(nombre_buscado));
            
            log_info(logger_storage, "## Solicitud Cargar Checkpoint: %s", nombre_buscado);
            
            t_superbloque superbloque = leer_superbloque(path_storage, logger_storage);
            uint32_t cant_entradas =(superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio* directorio = leer_directorio(path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, logger_storage);

            t_entrada_directorio* encontrada = NULL;
            if(directorio != NULL){
                for(uint32_t i = 0; i< cant_entradas; i++){
                    if(directorio[i].estado == 1 && strcmp(directorio[i].nombre, nombre_buscado)== 0){
                        encontrada = &directorio[i];
                        break;
                    }
                }
            }

            uint32_t resultado;


            if(encontrada == NULL){
                resultado = 1; //no existe

                enviar_paquete_seguro(socket_cliente, &resultado, sizeof(uint32_t));

            }else{
                uint32_t tamanio_total = encontrada -> tamanio;
                uint8_t* contenido = malloc(tamanio_total);
                uint32_t bytes_leidos = 0;
                uint32_t bloque_actual = encontrada -> primer_bloque;

                while(bloque_actual != FIN_DE_CADENA && bytes_leidos < tamanio_total){
                    log_info(logger_storage, "## Acceso Bloque - Checkpoint: %s - Bloque: %u", nombre_buscado, bloque_actual);
                    void* contenido_bloque = leer_bloque(path_storage, bloque_actual, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, logger_storage);

                    uint32_t bytes_a_copiar = tamanio_total - bytes_leidos;
                    if(bytes_a_copiar > superbloque.tam_bloque){
                        bytes_a_copiar = superbloque.tam_bloque;
                    }

                    memcpy(contenido + bytes_leidos, contenido_bloque, bytes_a_copiar);
                    bytes_leidos += bytes_a_copiar;
                    free(contenido_bloque);

                    bloque_actual = leer_entrada_fat(path_storage, bloque_actual, superbloque.tam_bloque, logger_storage);

                }

                resultado = 0; 
                enviar_paquete_seguro(socket_cliente, &resultado, sizeof(uint32_t));
                enviar_paquete_seguro(socket_cliente, &tamanio_total, sizeof(uint32_t));
                enviar_paquete_seguro(socket_cliente, contenido, tamanio_total);

                log_info(logger_storage, "## Carga Checkpoint: %s - Tamaño: %u completada", nombre_buscado, tamanio_total);

                free(contenido);
            }
            if(directorio != NULL){
                free(directorio);
            }
        
        }
        if (codigo_op == GUARDAR_CHECKPOINT){
            char nombre_buscado[23];
            recibir_paquete_seguro(socket_cliente, nombre_buscado, sizeof(nombre_buscado));

            uint32_t tamanio;
            recibir_paquete_seguro(socket_cliente, &tamanio, sizeof(uint32_t));

            uint8_t* contenido = malloc(tamanio);
            recibir_paquete_seguro(socket_cliente, contenido, tamanio);

            log_info(logger_storage, "## Solicitud Guardar Checkpoint: %s", nombre_buscado);

            t_superbloque superbloque = leer_superbloque(path_storage, logger_storage);
            uint32_t cant_entradas= (superbloque.cant_bloques_directorio * superbloque.tam_bloque) / sizeof(t_entrada_directorio);
            t_entrada_directorio* directorio = leer_directorio(path_storage, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, logger_storage);

            uint32_t resultado = 1; 

            if(directorio != NULL){
                int indice_existente = -1;
                int indice_libre = -1;

                for (uint32_t i = 0; i < cant_entradas; i++){
                    if(directorio[i].estado == 1 && strcmp(directorio[i].nombre,nombre_buscado) == 0){
                        indice_existente = i;
                    }

                    if(directorio[i].estado == 0 && indice_libre == -1){
                        indice_libre = i;
                    }
                }

                int indice_a_usar = -1;
                uint32_t bloques_viejos[superbloque.cant_bloques];
                uint32_t cant_bloques_viejos = 0;

                if(indice_existente != -1){
                    indice_a_usar = indice_existente;

                    uint32_t bloque_viejo = directorio[indice_existente].primer_bloque;
                    while(bloque_viejo != FIN_DE_CADENA){
                        bloques_viejos[cant_bloques_viejos] = bloque_viejo;
                        cant_bloques_viejos++;
                        bloque_viejo = leer_entrada_fat(path_storage, bloque_viejo, superbloque.tam_bloque, logger_storage);
                    }

                }else if(indice_libre != -1){
                    indice_a_usar = indice_libre;
                }else{
                    log_info(logger_storage, "## ERROR - Directorio lleno al intentar guardar: %s", nombre_buscado);
                }

                if(indice_a_usar != -1){
                    uint32_t cant_bloques_necesarios = (tamanio + superbloque.tam_bloque - 1) / superbloque.tam_bloque;
                    if(cant_bloques_necesarios == 0){
                        cant_bloques_necesarios = 1;
                    }

                    // Si se esta sobreescribiendo un checkpoint existente, sus bloques viejos
                    // (bloques_viejos, ya ordenados ascendentemente porque la cadena se arma asi)
                    // se liberan como parte de esta misma operacion atomica -- son el mismo recurso,
                    // no hace falta buscarle bloques completamente nuevos al contenido nuevo cuando
                    // los propios viejos alcanzan. Se mezclan ambas listas ascendentes (bloques
                    // propios a liberar + bloques libres genuinos) y se toman los primeros
                    // cant_bloques_necesarios en orden de numero de bloque.
                    uint32_t libres_encontrados[superbloque.cant_bloques];
                    uint32_t cant_libres_encontrados = buscar_n_bloques_libres(path_storage, cant_bloques_necesarios, libres_encontrados, superbloque.cant_bloques, superbloque.tam_bloque, logger_storage);

                    if(cant_bloques_viejos + cant_libres_encontrados < cant_bloques_necesarios){
                        log_info(logger_storage , "## ERROR - Falta de espacio en FAT al intentar guardar: %s", nombre_buscado);

                    }else {

                        uint32_t bloques_nuevos[superbloque.cant_bloques];
                        uint32_t bloques_a_liberar[superbloque.cant_bloques];
                        uint32_t cant_a_liberar = 0;

                        uint32_t i_viejo = 0, i_libre = 0, elegidos = 0;
                        while(elegidos < cant_bloques_necesarios){
                            int usar_viejo;
                            if(i_viejo < cant_bloques_viejos && i_libre < cant_libres_encontrados){
                                usar_viejo = bloques_viejos[i_viejo] < libres_encontrados[i_libre];
                            } else {
                                usar_viejo = (i_viejo < cant_bloques_viejos);
                            }

                            if(usar_viejo){
                                bloques_nuevos[elegidos] = bloques_viejos[i_viejo];
                                i_viejo++;
                            } else {
                                bloques_nuevos[elegidos] = libres_encontrados[i_libre];
                                i_libre++;
                            }
                            elegidos++;
                        }
                        // lo que sobra de la cadena vieja (no reutilizado para el contenido nuevo)
                        // se libera de verdad.
                        while(i_viejo < cant_bloques_viejos){
                            bloques_a_liberar[cant_a_liberar++] = bloques_viejos[i_viejo++];
                        }

                        t_entrada_directorio nueva_entrada;
                        nueva_entrada.estado = 1;
                        strncpy(nueva_entrada.nombre, nombre_buscado,23);
                        nueva_entrada.tamanio = tamanio;
                        nueva_entrada.primer_bloque = bloques_nuevos[0];

                        uint32_t id_asiento = iniciar_asiento(path_journal, logger_storage);

                        for (uint32_t i= 0; i < cant_a_liberar; i++){
                            registrar_mod_fat(path_journal, id_asiento, bloques_a_liberar[i], BLOQUE_LIBRE, logger_storage);

                        }

                        uint32_t bytes_escritos = 0;
                        for(uint32_t b = 0; b < cant_bloques_necesarios; b++){
                            uint32_t bytes_a_escribir = tamanio - bytes_escritos;
                            if(bytes_a_escribir > superbloque.tam_bloque){
                                bytes_a_escribir = superbloque.tam_bloque;
                            }

                            uint8_t* bloque_a_escribir = calloc(1, superbloque.tam_bloque);
                            memcpy(bloque_a_escribir, contenido + bytes_escritos, bytes_a_escribir);

                            registrar_mod_bloque(path_journal, id_asiento, bloques_nuevos[b], bloque_a_escribir, superbloque.tam_bloque, logger_storage);
                            free(bloque_a_escribir);

                            uint32_t valor_fat_siguiente = (b == cant_bloques_necesarios -1) ? FIN_DE_CADENA : bloques_nuevos[b+1];
                            registrar_mod_fat(path_journal, id_asiento, bloques_nuevos[b], valor_fat_siguiente, logger_storage);

                            bytes_escritos += bytes_a_escribir;
                        }

                        registrar_mod_directorio(path_journal, id_asiento, indice_a_usar, nueva_entrada, logger_storage);
                        usleep(retardo_commit * 1000);
                        marcar_commit(path_journal, id_asiento, logger_storage);

                        for(uint32_t i = 0; i < cant_a_liberar; i++){
                            escribir_entrada_fat(path_storage, bloques_a_liberar[i], BLOQUE_LIBRE, superbloque.tam_bloque, logger_storage);
                        }

                        bytes_escritos = 0;
                        for(uint32_t b = 0; b < cant_bloques_necesarios; b++){
                            uint32_t bytes_a_escribir = tamanio - bytes_escritos;
                            if(bytes_a_escribir > superbloque.tam_bloque){
                                bytes_a_escribir = superbloque.tam_bloque;
                            }

                            uint8_t* bloque_a_escribir = calloc(1, superbloque.tam_bloque);
                            memcpy(bloque_a_escribir, contenido + bytes_escritos, bytes_a_escribir);

                            
                            log_info(logger_storage, "## Acceso Bloque- Checkpoint: %s - Bloque: %u", nombre_buscado, bloques_nuevos[b]);
                            escribir_bloque(path_storage, bloques_nuevos[b], bloque_a_escribir, superbloque.cant_bloques, superbloque.tam_bloque, superbloque.cant_bloques_directorio, logger_storage);
                            free(bloque_a_escribir);

                            uint32_t valor_fat_siguiente = (b == cant_bloques_necesarios - 1) ? FIN_DE_CADENA : bloques_nuevos[b+1];
                            escribir_entrada_fat(path_storage, bloques_nuevos[b], valor_fat_siguiente, superbloque.tam_bloque, logger_storage);

                            bytes_escritos += bytes_a_escribir;

                    }

                        escribir_entrada_directorio(path_storage, indice_a_usar, nueva_entrada, superbloque.cant_bloques, superbloque.tam_bloque, logger_storage);

                        marcar_applied(path_journal, id_asiento, logger_storage);

                        log_info(logger_storage, "## Guardado Checkpoint: %s - Tamaño: %u completada", nombre_buscado, tamanio);

                        resultado = 0;
                    }
                }

                free(directorio);
                
            }

            enviar_paquete_seguro(socket_cliente, &resultado, sizeof(uint32_t));
            free(contenido);
        }
              
    }

    close(socket_cliente);
    return NULL;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printf("Uso: ./bin/storage [Archivo Config]\n");
        return EXIT_FAILURE;
    }

    
    config_storage = config_create(argv[1]);
    if (config_storage == NULL) {
        printf("No se pudo abrir el archivo de configuración: %s\n", argv[1]);
        return EXIT_FAILURE;
    }

    logger_storage = log_create("storage.log", "STORAGE", 1, log_level_from_string(config_get_string_value(config_storage, "LOG_LEVEL")));


    char* path_storage_dir = config_get_string_value(config_storage, "PATH_STORAGE");

    struct stat st = {0};
    if (stat(path_storage_dir, &st) == -1){
        mkdir(path_storage_dir, 0755);
        log_info(logger_storage, "Se creo la carpeta de storage: %s", path_storage_dir);
    }

    
    if (path_storage_dir[strlen(path_storage_dir) -1] == "/"[0]){
        snprintf(path_storage, sizeof(path_storage), "%sbloques.dat", path_storage_dir);
        snprintf(path_journal, sizeof(path_journal), "%sjournal.dat", path_storage_dir);
    } else {
        snprintf(path_storage, sizeof(path_storage), "%s/bloques.dat", path_storage_dir);
        snprintf(path_journal, sizeof(path_journal), "%s/journal.dat", path_storage_dir);
    }


    cant_bloques = config_get_int_value(config_storage, "CANT_BLOQUES");
    tam_bloque = config_get_int_value(config_storage, "TAM_BLOQUE");
    cant_bloques_directorio = config_get_int_value(config_storage, "BLOQUES_DIRECTORIO");
    retardo_acceso_bloque = config_get_int_value(config_storage, "RETARDO_ACCESO_BLOQUE");
    retardo_commit = config_get_int_value(config_storage, "RETARDO_COMMIT");

    if(!inicializar_filesystem(path_storage, cant_bloques,tam_bloque, cant_bloques_directorio, logger_storage)){
        log_error(logger_storage, "No se pudo inicializar el filesystem.");
        return EXIT_FAILURE;
    }

    recuperar_journal(path_journal, path_storage, cant_bloques, tam_bloque, cant_bloques_directorio, logger_storage);

    char* puerto_escucha = config_get_string_value(config_storage, "PUERTO_ESCUCHA");
    int socket_servidor = iniciar_servidor_escucha(puerto_escucha);
    log_info(logger_storage, "Storage escuchando en el puerto %s...", puerto_escucha);

    //arma el bloque de datos para el hilo de consola y lo lanza en paralelo, asi no bloquea el accept() de abajo. 
    t_args_consola args_consola;
    args_consola.path_storage= path_storage;
    args_consola.cant_bloques= cant_bloques;
    args_consola.tam_bloque = tam_bloque;
    args_consola.cant_bloques_directorio = cant_bloques_directorio;
    args_consola.logger = logger_storage;

    pthread_t hilo_consola;
    pthread_create(&hilo_consola, NULL, consola_storage, &args_consola);
    pthread_detach(hilo_consola);



    while (1) {
        int* socket_cliente = malloc(sizeof(int));
        *socket_cliente = accept(socket_servidor, NULL, NULL);
        if (*socket_cliente < 0) {
            free(socket_cliente);
            continue;
        }

        pthread_t hilo_atencion;
        pthread_create(&hilo_atencion, NULL, atender_cliente_storage, socket_cliente);
        pthread_detach(hilo_atencion);
    }

    config_destroy(config_storage);
    log_destroy(logger_storage);
    return EXIT_SUCCESS;

}
