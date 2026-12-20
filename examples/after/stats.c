static int is_empty(int n) { return n == 0; }

int clamp(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

int sum_range(const int *items, int count) {
    int acc = 0;
    for (int idx = 0; idx < count; idx++) acc += items[idx];
    return acc;
}

int count_over(const int *a, int n, int limit) {
    int hits = 0;
    for (int i = 0; i < n; i++)
        if (a[i] >= limit) hits++;
    return hits;
}

int average(const int *a, int n) {
    if (is_empty(n)) return 0;
    return sum_range(a, n) / n;
}
