#include "filesystem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "bloques.h"

//cantidad de bloques que ocupa la FAT (una entrada uint32_t por bloque, redondeando hacia arriba)
static uint32_t bloques_fat(uint32_t cant_bloques, uint32_t tam_bloque){
    return (cant_bloques * sizeof(uint32_t) + tam_bloque -1) / tam_bloque;
}

//el directorio empieza despues del superbloque (bloque 0 ) y de la FAT
static off_t offset_directorio(uint32_t cant_bloques, uint32_t tam_bloque){
    return (off_t) (1+ bloques_fat(cant_bloques, tam_bloque)) * tam_bloque;
}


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

    //2. FAT: una entrada por cada bloque del volumen. Los bloques del superbloque, la FAT
    //   y el directorio se marcan como reservados; el resto (bloques de datos) como libres.
    uint32_t cant_reservados = 1 + bloques_fat(cant_bloques, tam_bloque) + cant_bloques_directorio;
    for (uint32_t i = 0; i < cant_bloques; i++){
        uint32_t entrada = (i < cant_reservados) ? BLOQUE_RESERVADO : BLOQUE_LIBRE;
        fwrite(&entrada, sizeof(uint32_t), 1, archivo);
    }
    // completar con ceros el último bloque de la FAT
    uint32_t padding_fat = bloques_fat(cant_bloques, tam_bloque) * tam_bloque - cant_bloques * sizeof(uint32_t);
    if (padding_fat > 0) {
        char* ceros_fat = calloc(1, padding_fat);
        fwrite(ceros_fat, padding_fat, 1, archivo);
        free(ceros_fat);
    }

    //3. directorio: todas las entradas en cero (estado = 0 = libre)

    char* bloque_vacio = calloc(1, tam_bloque);
    for (uint32_t i=0; i< cant_bloques_directorio; i++){
        fwrite(bloque_vacio, tam_bloque,1, archivo);
    }
    free(bloque_vacio);

    //4. bloques de datos: el volumen completo mode exactamente cant_bloques* tam_bloque
    fflush(archivo);
    off_t tamanio_total =(off_t) cant_bloques * tam_bloque;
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

        // Ademas de la firma, hay que validar que la geometria guardada coincida con la
        // config actual: si alguna vez se corrio Storage con otro CANT_BLOQUES/TAM_BLOQUE/
        // BLOQUES_DIRECTORIO apuntando a esta misma carpeta, la firma sigue siendo valida
        // pero el archivo tiene bloques/FAT/directorio ubicados en otros offsets. Sin este
        // chequeo, Storage seguiria operando sobre el archivo viejo con las cuentas de la
        // config nueva, y los checkpoints terminarian en bloques incorrectos.
        if (superbloque.cant_bloques == cant_bloques &&
            superbloque.tam_bloque == tam_bloque &&
            superbloque.cant_bloques_directorio == cant_bloques_directorio) {
            log_info(logger, "El filesystem ya existe y es valido, no se formatea.");
            return 1;
        }

        log_error(logger, "El filesystem existente tiene una geometria distinta a la configurada "
                           "(CANT_BLOQUES/TAM_BLOQUE/BLOQUES_DIRECTORIO no coinciden). Se reformatea.");
        return formatear_filesystem(path, cant_bloques, tam_bloque, cant_bloques_directorio, logger);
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
    esperar_acceso_bloque();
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
    esperar_acceso_bloque();
    fseeko(archivo, offset_directorio(cant_bloques, tam_bloque), SEEK_SET);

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

    esperar_acceso_bloque();
    off_t offset_entrada = offset_directorio(cant_bloques, tam_bloque) +  ((off_t) indice * sizeof(t_entrada_directorio));

    fseeko(archivo, offset_entrada, SEEK_SET);

    fwrite(&entrada,  sizeof(t_entrada_directorio), 1, archivo);

    fclose(archivo);

}
