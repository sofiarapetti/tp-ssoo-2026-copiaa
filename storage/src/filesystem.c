#include "filesystem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "bloques.h"

static int formatear_filesystem(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger) {
    FILE* archivo = fopen(path, "wb+");
    if(archivo == NULL){
        log_error(logger, "No se pudo crear el archivo de storage: %s", path);
        return 0; 
    }

    // 1. superbloque: lo armamos en memoria y lo escribimos, completnado con ceros hasta ocupar un bloque entero.
    t_superbloque superbloque;
    memset(&superbloque, 0, sizeof(t_superbloque));
    memcpy(superbloque.firma, FIRMA_FS, TAM_FIRMA);
    superbloque.tam_bloque = tam_bloque;
    superbloque.cant_bloques = cant_bloques;
    superbloque.cant_bloques_directorio = cant_bloques_directorio;

    fwrite(&superbloque, sizeof(t_superbloque), 1, archivo);

    uint32_t padding_superbloque = tam_bloque - sizeof(t_superbloque);
    char* ceros_superbloque = calloc(1, padding_superbloque);
    fwrite(ceros_superbloque, padding_superbloque, 1, archivo);
    free(ceros_superbloque);

    //2. FAT: una entrada en 0 (libre) por cada bloque de datos 
    uint32_t entrada_fat_libre = BLOQUE_LIBRE;
    for (uint32_t i = 0; i < cant_bloques; i++){
        fwrite(&entrada_fat_libre, sizeof(uint32_t), 1, archivo);
    }

    //3. directorio: todas las entradas en cero (estado = 0 = libre)

    char* bloque_vacio = calloc(1, tam_bloque);
    for (uint32_t i=0; i< cant_bloques_directorio; i++){
        fwrite(bloque_vacio, tam_bloque,1, archivo);
    }
    free(bloque_vacio);

    //4. bloques de datos: no hace falta escribir nada, solo reservamos en el archivo
    fflush(archivo);
    off_t tamanio_hasta_ahora = ftello(archivo);
    off_t tamanio_total = tamanio_hasta_ahora + ((off_t) cant_bloques * tam_bloque);
    ftruncate(fileno(archivo), tamanio_total);

    fclose(archivo);

    log_info(logger, "Filesystem formateado correctamente en %s (%u bloques de %u bytes).", path, cant_bloques, tam_bloque);
    return 1;


}

int inicializar_filesystem(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger) {
    FILE* archivo = fopen(path, "rb+"); //abre el archivo para leer y escribir en binario, pero no lo crea si no existe, por eso si devuelve NULL sabemos que falta. 

    if(archivo == NULL){
        log_info(logger, "NO existe el archivo de storage (%s), se va a formatear.", path);
        return formatear_filesystem(path, cant_bloques, tam_bloque, cant_bloques_directorio, logger);

    }

    t_superbloque superbloque;
    fread(&superbloque, sizeof(t_superbloque), 1, archivo); //lee del archivo justo los bytes que ocupa con un t_superbloque y los guarda en la variable superbloque 
    fclose (archivo);

    if (strncmp(superbloque.firma, FIRMA_FS, TAM_FIRMA) == 0) { //  compara la firma leida contra la esperada , si da 0 es porque son iguales
        log_info(logger, "El filesystem ya existe y es valido, no se formatea.");
        return 1;
    }

    log_error(logger, "El archivo de storage  existe pero no tiene una firma de filesystem valida.");
    return formatear_filesystem(path, cant_bloques, tam_bloque, cant_bloques_directorio, logger);
}

t_superbloque leer_superbloque(char* path, t_log* logger){
    t_superbloque superbloque;
    FILE*  archivo = fopen(path, "rb");
    if(archivo == NULL){
        log_error (logger, "No se pudo abrir el archivo de storage para leer el superbloque");
        return superbloque;
    }

    fread(&superbloque, sizeof(t_superbloque), 1 , archivo);
    fclose(archivo);

    return superbloque;
}

t_entrada_directorio* leer_directorio(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorrio, t_log* logger){
    uint32_t cant_entradas = (cant_bloques_directorrio * tam_bloque) / sizeof(t_entrada_directorio);
    t_entrada_directorio* entradas= malloc(cant_entradas * sizeof(t_entrada_directorio));
    FILE* archivo = fopen (path, "rb");
    if(archivo == NULL) {
        log_error(logger, "No se pudo abrir el archivo de storage para leer el directorio");
        free(entradas);
        return NULL;
    }

    off_t offset_directorio = (off_t) tam_bloque + ((off_t) cant_bloques * sizeof(uint32_t));
    fseeko(archivo, offset_directorio, SEEK_SET);

    fread(entradas, sizeof(t_entrada_directorio), cant_entradas, archivo);

    fclose(archivo);
    return entradas;
}

void escribir_entrada_directorio(char* path, uint32_t indice, t_entrada_directorio entrada, uint32_t cant_bloques, uint32_t tam_bloque, t_log* logger){
    FILE* archivo = fopen(path, "rb+");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para escribir el directorio");
        return;
    }

    off_t offset_directorio = (off_t) tam_bloque + ((off_t) cant_bloques * sizeof(uint32_t));
    off_t offset_entrada = offset_directorio +  ((off_t) indice * sizeof(t_entrada_directorio));

    fseeko(archivo, offset_entrada, SEEK_SET);

    fwrite(&entrada,  sizeof(t_entrada_directorio), 1, archivo);

    fclose(archivo);

}
