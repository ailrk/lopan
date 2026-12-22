using App.Util;
namespace App {
    public static class Main {
        public static int Area(int n) { return U.Twice(n) + Inner(n) + U.Secret(n) + Dup(n); }
        public static int Shadow(int Twice) { return Twice + 1; }
    }
}
