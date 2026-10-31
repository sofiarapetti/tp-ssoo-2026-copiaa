#ifndef ENTRENAMIENTO_H_
#define ENTRENAMIENTO_H_

#include <utils/utils.h>

// Ejecuta FORWARD / BACKWARD / UPDATE.
// Devuelve 1 si el Job puede seguir en el Core, 0 si hubo Page Fault
// (en ese caso el contexto ya queda armado para devolverse al Planificador).
int ejecutar_entrenamiento(contexto_ejecucion_t* contexto, char** tokens);

#endif