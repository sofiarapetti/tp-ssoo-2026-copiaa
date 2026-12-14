#include "bloques.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void esperar_acceso_bloque(void){
    usleep(retardo_acceso_bloque* 1000);
}

off_t calcular_offset_bloque(uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio){
    (void) cant_bloques;
    (void) cant_bloques_directorio;
    return (off_t) numero_bloque * tam_bloque;
}

void* leer_bloque(char* path, uint32_t numero_bloque, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger){
    FILE* archivo = fopen(path, "rb");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para leer el bloque %u", numero_bloque);
        return NULL;
    }
    esperar_acceso_bloque();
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
    esperar_acceso_bloque();
    off_t offset = calcular_offset_bloque(numero_bloque, cant_bloques, tam_bloque,cant_bloques_directorio);
    fseeko(archivo, offset,SEEK_SET);

    fwrite(contenido, tam_bloque,1,archivo);


    fclose(archivo);
}

int buscar_bloque_libre(char* path, uint32_t cant_bloques, uint32_t tam_bloque, uint32_t cant_bloques_directorio, t_log* logger) {
    FILE* archivo = fopen(path, "rb");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para buscar un bloque libre ");
        return -1;
    }
    esperar_acceso_bloque();
    fseeko(archivo, tam_bloque, SEEK_SET); //la FAT arranca justo despues del superbloque
    
    uint32_t entrada_fat;
    for(uint32_t i = 0; i < cant_bloques; i++) {
        fread(&entrada_fat, sizeof(uint32_t), 1, archivo);
        if(entrada_fat == BLOQUE_LIBRE){
            fclose(archivo);
            return i;
        }
    }

    fclose(archivo);

    log_error(logger, "No hay bloques libres:no hay espacio en el filesystem");
    return -1;
} 

uint32_t buscar_n_bloques_libres(char* path, uint32_t cant_necesarios, uint32_t* bloques_encontrados, uint32_t cant_bloques, uint32_t tam_bloque, t_log* logger){
    FILE* archivo = fopen(path, "rb");
    if(archivo == NULL ){
        log_error(logger, "No se pudo abrir el archivo de storage para buscar bloques libres");
        return 0;
    }
    esperar_acceso_bloque();
    fseeko(archivo, tam_bloque, SEEK_SET);

    uint32_t encontrados = 0;
    uint32_t entrada_fat;

    for(uint32_t i = 0; i < cant_bloques && encontrados < cant_necesarios; i++){
        fread(&entrada_fat, sizeof(uint32_t), 1, archivo);
        if(entrada_fat == BLOQUE_LIBRE){
            bloques_encontrados[encontrados] = i;
            encontrados++;
        }
    }

    fclose(archivo);
    return encontrados;


}

uint32_t leer_entrada_fat(char* path, uint32_t numero_bloque, uint32_t tam_bloque, t_log* logger){
    FILE* archivo = fopen(path, "rb");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para leer la FAT");
        return BLOQUE_LIBRE;
    }
    esperar_acceso_bloque();
    off_t offset = (off_t) tam_bloque + ((off_t) numero_bloque * sizeof(uint32_t));
    fseeko(archivo, offset, SEEK_SET);

    uint32_t entrada_fat;
    fread(&entrada_fat, sizeof (uint32_t), 1, archivo);

    log_info(logger, "## Acceso FAT - Entrada: %u - Valor: 0x%X", numero_bloque, entrada_fat);

    fclose(archivo);
    return entrada_fat;
}

void escribir_entrada_fat(char* path, uint32_t numero_bloque, uint32_t valor, uint32_t tam_bloque, t_log* logger){
    FILE* archivo = fopen(path, "rb+");
    if(archivo == NULL){
        log_error(logger, "No se pudo abrir el archivo de storage para escribir en la FAT");
        return;
    }
    esperar_acceso_bloque();
    off_t offset = (off_t) tam_bloque + ((off_t) numero_bloque * sizeof(uint32_t));
    fseeko(archivo, offset, SEEK_SET);

    fwrite(&valor,  sizeof(uint32_t), 1, archivo);

    log_info(logger, "## Acceso FAT - Entrada: %u - Valor: 0x%X", numero_bloque, valor);

    fclose(archivo);

}