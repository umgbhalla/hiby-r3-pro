/* dsd_alloc.h - forced into the dsd sources by run.sh so that test_alloc.c sees every
 * allocation and can make any one of them fail. Tests only. */
#include <stdlib.h>
void *dsd_test_malloc(size_t n);
void *dsd_test_calloc(size_t n, size_t size);
void  dsd_test_free(void *p);
#define malloc(n)    dsd_test_malloc(n)
#define calloc(n, s) dsd_test_calloc(n, s)
#define free(p)      dsd_test_free(p)
