#ifndef SYSCALLS_H_
#define SYSCALLS_H_

#include <utils/utils.h>

// Ejecuta ALLOC, FREE, LOAD_BATCH, LABEL, REPORT, SAVE_CHECKPOINT,
// LOAD_CHECKPOINT y DELETE_CHECKPOINT.
// Devuelve 1 si el Job sigue en este Core (syscalls no bloqueantes) o
// 0 si hay que devolver el contexto al Planificador (bloqueantes, page fault, error).
int ejecutar_syscall(contexto_ejecucion_t* contexto, int socket_planificador, char** tokens);

// Si la última syscall opera sobre memoria, envía los pares
// [DireccionFisica;Tamaño]. Llamar justo DESPUÉS de enviar el contexto.
// Si no hay nada pendiente no hace nada.
void syscalls_enviar_payload(int socket_planificador);

#endif