#pragma once
/* Darwin's POSIX semaphore type. Named semaphore operations are not available. */
typedef int sem_t;
#define SEM_FAILED ((sem_t *)-1)
