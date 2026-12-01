public class Hot {
    static int add(int a, int b) { return a + b; }
    static int work(int n) { int s = 0; for (int i = 0; i < n; i++) s = add(s, i); return s; }
    public static void main(String[] a) { int t = 0; for (int r = 0; r < 900; r++) t += work(200000); System.out.println(t); }
}
