import java.nio.*; import java.util.*;
public class NativeBench {
    static int sink; static int N = 300000;
    static int f(int a) { return a + 1; }
    public static void main(String[] a) {
        long t; int s = 0;
        t = System.nanoTime(); for (int i = 0; i < N; i++) s += f(i); rep("java static call (ref)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) s += Float.floatToRawIntBits(i * 0.5f); rep("Float.floatToRawIntBits", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) s += (int) Math.floor(i * 0.5); rep("Math.floor", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) s += (int) Math.sin(i); rep("Math.sin", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) s += Math.abs(i - 5); rep("Math.abs", t);
        ByteBuffer bb = ByteBuffer.allocateDirect(1 << 16).order(ByteOrder.nativeOrder()); IntBuffer ib = bb.asIntBuffer(); FloatBuffer fb = bb.asFloatBuffer();
        t = System.nanoTime(); for (int i = 0; i < N; i++) { bb.position(i & 255); } rep("ByteBuffer.position(int)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { bb.clear(); } rep("ByteBuffer.clear()", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { fb.position(3); } rep("FloatBuffer.position(int)", t);
        int[] raw = new int[2048];
        t = System.nanoTime(); for (int i = 0; i < N / 20; i++) { ib.clear(); ib.put(raw, 0, 32); } rep("IntBuffer.put(int[],0,32) x(N/20)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { fb.put(i & 1023, 1f); } rep("FloatBuffer.put(i,f)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += ib.get(i & 1023); } rep("IntBuffer.get(i)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += bb.remaining(); } rep("ByteBuffer.remaining()", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += Thread.currentThread() == null ? 1 : 0; } rep("Thread.currentThread()", t);
        String str = "hello world";
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += str.length() + str.charAt(i % 11); } rep("String.length+charAt", t);
        ArrayList<Integer> al = new ArrayList<Integer>(); for (int i = 0; i < 100; i++) al.add(i);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += al.get(i % 100); } rep("ArrayList.get + unbox", t);
        HashMap<Integer,Integer> hm = new HashMap<Integer,Integer>(); for (int i = 0; i < 100; i++) hm.put(i, i);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { s += hm.get(i % 100); } rep("HashMap.get(boxed)", t);
        t = System.nanoTime(); for (int i = 0; i < N / 10; i++) { StringBuilder sb = new StringBuilder(); sb.append("a").append(i); s += sb.toString().length(); } rep("StringBuilder (N/10)", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { Object o = new Object(); s += o == null ? 0 : 1; } rep("new Object()", t);
        t = System.nanoTime(); for (int i = 0; i < N; i++) { float[] x = new float[4]; s += x.length; } rep("new float[4]", t);
        System.out.println(s);
    }
    static void rep(String n, long t0) { long d = System.nanoTime() - t0; System.err.println(String.format("%-36s %8d ns/iter", n, d / N)); }
}
