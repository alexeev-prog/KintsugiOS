#include <stdio.h>

static int square(int x) {
    return x * x;
}

int main(void) {
    int sum = 0;
    for (int i = 0; i < 3; i++) {
        sum += square(i);
        printf("%d ", i);
    }

    int x = 5;
    int y = x++;
    int z = ++x;
    printf("\nsum=%d x=%d y=%d z=%d\n", sum, x, y, z);
    printf("%d %d %d\n", -7, -123, 42);
    return 0;
}
