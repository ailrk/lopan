#include "u.h"
static int secret(int x) {
    return x;
}
int twice(int x) {
    return x * 2;
}
int outer(int x) {
    enum {
        inner = 3
    };
    return x + inner;
}
