#ifndef CALDERA_CMODEL_H
#define CALDERA_CMODEL_H
#include <stdint.h>
/* The calculator's model: an expression being typed, and exact fixed-point evaluation (6 decimal places, no floating point: programs have none). Operators + - * / with the usual precedence,
 * parentheses and unary minus; every operation truncates toward zero at 6 decimals; any result outside +-9.22e12 (the int64 range at that scale) or a division by zero is an error, never a
 * wrong number. Pure code. */
#define CM_SCALE 1000000
#define CM_EXPR 96
typedef enum { CM_OK = 0, CM_E_SYNTAX = 1, CM_E_DIVZERO = 2, CM_E_RANGE = 3, CM_E_EMPTY = 4 } cm_err;
int cm_eval(const char *expr, int64_t *value);                 /* cm_err; *value is the result scaled by CM_SCALE when CM_OK */
void cm_format(int64_t value, char out[32]);                   /* "-12.5", "3", "0.000001": trailing zeros dropped */
typedef struct { char expr[CM_EXPR]; int len; char result[32]; int has_result; int err; } cm_t;
void cm_init(cm_t *c);
int cm_key(cm_t *c, int key);                                  /* digits . + - * / ( ) append; 8/127 delete the last character; 'C'/'c'/27 clear; '=' or '\n' evaluate. Returns 1 if anything changed. Typing a digit or '(' after a result starts a new expression; an operator continues from the result */
const char *cm_err_text(int err);
#endif
