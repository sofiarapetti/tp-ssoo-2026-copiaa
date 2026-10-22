#include "bloques.h"
#include <stdio.h>
#include <stdlib.h>

off_t calcular_offset_bloque(uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio){
    off_t offset_fat = (off_t) cant_bloques *  sizeof(uint32_t);
    off_t offset_directorio  = (off_t) cant_bloques_directorio * tam_bloque;
    off_t offset_bloques_datos = tam_bloque + offset_fat + offset_directorio;

    return offset_bloques_datos + ((off_t) numero_bloque * tam_bloque);
    
}

void* leer_bloque(char* path, uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger){
    FILE* archivo = fopen(path, "rb");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para leer el bloque %u", numero_bloque);
        return NULL;
    }

    off_t offset = calcular_offset_bloque(numero_bloque, cant_bloques, tam_bloque, cant_bloques_directorio);
    fseeko(archivo, offset, SEEK_SET);

    void* buffer = malloc(tam_bloque);
    fread(buffer, tam_bloque,1,archivo);

    fclose(archivo);
    return buffer; 
}

void escribir_bloque(char* path, uint32_t numero_bloque, void* contenido, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger){
    FILE* archivo = fopen (path, "rb+");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para escribir el bloque %u", numero_bloque);
        return;
    }

    off_t offset = calcular_offset_bloque(numero_bloque, cant_bloques, tam_bloque,cant_bloques_directorio);
    fseeko(archivo, offset,SEEK_SET);

    fwrite(contenido, tam_bloque,1,archivo);


    fclose(archivo);
}