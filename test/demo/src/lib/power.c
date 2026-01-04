#include "power.h"

int power(int b, int n)
{
    int result = 1;

    for (int i = 0; i < n; i ++)
    {
        result *= b;
    }

    return result;
}
