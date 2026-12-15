/* Included by the private kernel32.c overlay. The HLE machine lock
 * serializes all access to handles, event state and queue links. Only an
 * infinite single-event wait can park here. Other waits keep try_take. */
typedef struct nb_waiter {
    struct nb_waiter *next;
    pthread_mutex_t mutex;
    pthread_cond_t ready;
    int released;
} nb_waiter;

typedef struct {
    int manual, signaled;
    nb_waiter *head, *tail;
} hevent;

static void nb_park_event(hevent *e) {
    nb_waiter node = { .mutex = PTHREAD_MUTEX_INITIALIZER,
                       .ready = PTHREAD_COND_INITIALIZER };
    if (e->tail) e->tail->next = &node;
    else e->head = &node;
    e->tail = &node;

    /* Register before dropping the machine. A completion between the
     * unlock and cond_wait is retained in released. Never reacquire the
     * machine while holding a node mutex. */
    hle_block_begin();
    pthread_mutex_lock(&node.mutex);
    while (!node.released) pthread_cond_wait(&node.ready, &node.mutex);
    pthread_mutex_unlock(&node.mutex);
    pthread_cond_destroy(&node.ready);
    pthread_mutex_destroy(&node.mutex);
    hle_block_end();
    /* The handle may have closed and been reused. Do not touch e again. */
}

static void nb_release_waiter(hevent *e) {
    nb_waiter *w = e->head;
    e->head = w->next;
    if (!e->head) e->tail = NULL;
    pthread_mutex_lock(&w->mutex);
    w->released = 1;
    pthread_cond_signal(&w->ready);
    pthread_mutex_unlock(&w->mutex);
}

static void nb_signal_event(hevent *e) {
    /* A completed wait stays completed across an immediate ResetEvent.
     * An auto-reset event holds at most one unconsumed signal. */
    if (!e->manual && e->head) {
        nb_release_waiter(e);
        return;
    }
    e->signaled = 1;
    while (e->head) nb_release_waiter(e);
}

static void nb_close_event(void *obj) {
    /* Preserve the port's completion-on-close convention for waiters. */
    hevent *e = obj;
    while (e->head) nb_release_waiter(e);
    free(e);
}
