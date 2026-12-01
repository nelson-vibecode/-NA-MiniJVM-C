import java.util.*;
public class TestCall {
    interface Shape { double area(); default String name() { return "shape"; } }
    static class Sq implements Shape { double s; Sq(double s) { this.s = s; } public double area() { return s * s; } }
    static class Ci implements Shape { double r; Ci(double r) { this.r = r; } public double area() { return 3 * r * r; } public String name() { return "circle"; } }
    static abstract class A { abstract int f(int x); int g(int x) { return f(x) + 1; } }
    static class B extends A { int f(int x) { return x * 2; } }
    static class C extends B { int f(int x) { return super.f(x) + 100; } }
    static long fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
    static long wide(long a, int b, double c, long d) { return a + b + (long) c + d; }
    static int depth(int n) { return n == 0 ? 0 : 1 + depth(n - 1); }
    static int thrower(int n) { if (n == 0) throw new IllegalStateException("deep"); return thrower(n - 1) + 1; }
    static int fin(int n) { try { return thrower(n); } catch (IllegalStateException e) { return -n; } finally { counter++; } }
    static int counter;
    static int sw(int x) { switch (x) { case 1: return 10; case 5: return 50; default: return -1; } }
    public static void main(String[] args) {
        Shape[] sh = { new Sq(2), new Ci(1), new Sq(3) };
        double t = 0; String names = ""; for (Shape s : sh) { t += s.area(); names += s.name() + ","; }
        System.out.println(t + " " + names);
        A[] as = { new B(), new C(), new B() }; int x = 0; for (A a : as) x += a.g(5); System.out.println(x);
        System.out.println(fib(20) + " " + wide(1L << 33, 5, 2.9, 7L) + " " + depth(1000));
        System.out.println(fin(10) + " " + fin(3) + " " + counter);
        try { depth(100000); } catch (StackOverflowError e) { System.out.println("SO caught"); }
        System.out.println(sw(1) + " " + sw(5) + " " + sw(9));
        List<Integer> l = new ArrayList<Integer>(); for (int i = 0; i < 50; i++) l.add(i * i); int sum = 0; for (int v : l) sum += v; System.out.println(sum);
        StringBuilder sb = new StringBuilder(); for (int i = 0; i < 5; i++) sb.append(i).append(':'); System.out.println(sb);
        int[][] g = new int[3][4]; g[2][3] = 7; System.out.println(g[2][3] + g.length + g[0].length);
        Object o = new Ci(2); System.out.println((o instanceof Shape) + " " + (o instanceof Sq) + " " + ((Shape) o).area());
    }
}
