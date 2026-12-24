/* C sample */
#include <stdio.h>
#define SQUARE(x) \
    ((x) * (x))

typedef struct node { struct node *next; uint32_t value; } node_t;

static int sum(const node_t *list)
{
    int total = 0;
    while (list != NULL) { total += list->value; list = list->next; }
    printf("total: %d\n", total);
    return total;
}
