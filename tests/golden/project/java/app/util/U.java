package app.util;
public class U {
    public static int twice(int x) { return x * 2; }
    public static int outer(int x) {
        int inner = 3;
        return x + inner;
    }
    private static int secret(int x) { return x; }
}
