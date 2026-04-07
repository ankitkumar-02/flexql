#ifndef FLEXQL_H
#define FLEXQL_H

/*
 * FlexQL Public API Header
 * Include this file in your application to use FlexQL.
 */

#define FLEXQL_OK    0
#define FLEXQL_ERROR 1

/* Opaque handle - internal details hidden from user */
typedef struct FlexQL FlexQL;

/* Connect to server */
int flexql_open(const char *host, int port, FlexQL **db);

/* Disconnect and free resources */
int flexql_close(FlexQL *db);

/*
 * Execute SQL. For SELECT, callback is called once per row.
 * callback(arg, columnCount, values[], columnNames[]) -> 0=continue, 1=abort
 * On error, *errmsg is set (free with flexql_free)
 */
int flexql_exec(
    FlexQL *db,
    const char *sql,
    int (*callback)(void *, int, char **, char **),
    void *arg,
    char **errmsg
);

/* Free memory allocated by FlexQL API */
void flexql_free(void *ptr);

#endif /* FLEXQL_H */
