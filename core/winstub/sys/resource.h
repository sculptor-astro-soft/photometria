/* Windows no tiene setpriority: la prioridad baja se pide al lanzar el proceso (sas_spawn_bg). */
#ifndef SAS_WINSTUB_RESOURCE_H
#define SAS_WINSTUB_RESOURCE_H
#define PRIO_PROCESS 0
static inline int setpriority(int which, int who, int prio) { (void)which; (void)who; (void)prio; return 0; }
#endif
