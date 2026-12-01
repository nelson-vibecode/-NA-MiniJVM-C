public class Bench {
    static int counter; static final int K = 3;
    int fld;
    static int add(int a, int b) { return a + b; }
    int vget() { return fld; }
    static class Sub extends Bench { int vget() { return fld + 1; } }
    static float f3(float x, float y, float z) { return x * y + z; }
    public static void main(String[] args) {
        long t0 = System.nanoTime();
        int s = 0;
        for (int i = 0; i < 2000000; i++) s = add(s, i & 7);                     // invokestatic
        long t1 = System.nanoTime();
        Bench b = new Bench(), c = new Sub();
        for (int i = 0; i < 2000000; i++) s += (i & 1) == 0 ? b.vget() : c.vget(); // invokevirtual
        long t2 = System.nanoTime();
        for (int i = 0; i < 3000000; i++) { counter += K; b.fld = counter; s += b.fld; } // getstatic/putstatic/fields
        long t3 = System.nanoTime();
        int[] arr = new int[1024]; for (int i = 0; i < 4000000; i++) arr[i & 1023] += i;  // arrays
        long t4 = System.nanoTime();
        float fs = 0; for (int i = 0; i < 1000000; i++) fs += f3(i, 2f, 1f);     // float calls
        long t5 = System.nanoTime();
        System.out.println(s + " " + arr[5] + " " + fs);
        System.err.println("static " + (t1 - t0) / 1000000 + "ms  virtual " + (t2 - t1) / 1000000 + "ms  fields " + (t3 - t2) / 1000000 + "ms  array " + (t4 - t3) / 1000000 + "ms  float " + (t5 - t4) / 1000000 + "ms");
    }
}
