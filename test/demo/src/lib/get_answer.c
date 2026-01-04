#include "get_answer.h"

#include "fib.h"
#include "power.h"

#include <stdio.h>

int get_answer(int b, int n, int f)
{
    return power(b, n) + fib(f);
}
