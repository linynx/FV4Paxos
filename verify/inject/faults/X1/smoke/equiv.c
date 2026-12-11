#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef int64_t PaxosInt;

int main(void)
{
    unsigned long checked = 0;
    unsigned long differ = 0;
    for (size_t total = 0; total <= 4096; ++total) {
        for (PaxosInt success = -3; success <= (PaxosInt)total + 3; ++success) {
            int original = success >= (PaxosInt)(total / 2) + 1;
            int rewritten = success > (PaxosInt)(total / 2);
            ++checked;
            if (original != rewritten) {
                ++differ;
                printf("differ total=%zu success=%" PRId64 "\n", total, success);
            }
        }
    }
    printf("c equivalence: totals 0..4096, success -3..total+3, checked=%lu differ=%lu\n",
           checked, differ);
    return differ == 0 ? 0 : 1;
}
