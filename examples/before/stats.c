int clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int sum_range(const int *a, int n) {
    int total = 0;
    for (int i = 0; i < n; i++) total += a[i];
    return total;
}

int count_over(const int *a, int n, int limit) {
    int c = 0;
    for (int i = 0; i < n; i++)
        if (a[i] > limit) c++;
    return c;
}

int average(const int *a, int n) {
    if (n == 0) return 0;
    return sum_range(a, n) / n;
}
