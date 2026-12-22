namespace App.Util {
    public static class U {
        public static int Twice(int x) { return x * 2; }
        public static int Outer(int x) {
            int Inner(int y) { return y; }
            return Inner(x);
        }
        private static int Secret(int x) { return x; }
    }
}
