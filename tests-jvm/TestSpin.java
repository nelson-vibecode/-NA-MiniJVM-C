import java.util.concurrent.atomic.*;
public class TestSpin {
    static volatile boolean go = false; static int calls = 0;
    static int f(int x) { return x + 1; }
    public static void main(String[] a) throws Exception {
        Thread t = new Thread() { public void run() { try { Thread.sleep(30); } catch (InterruptedException e) {} go = true; } };
        t.start();
        int n = 0; while (!go) { n = f(n); }      // espera ocupada: precisa de preempção
        System.out.println("spin saiu, n>0=" + (n > 0));
        AtomicInteger ai = new AtomicInteger();
        Thread[] ts = new Thread[4]; for (int i = 0; i < 4; i++) { ts[i] = new Thread() { public void run() { for (int k = 0; k < 20000; k++) ai.incrementAndGet(); } }; ts[i].start(); }
        for (Thread x : ts) x.join(); System.out.println("atomic=" + ai.get());
        Thread ex = new Thread() { public void run() { try { Thread.sleep(20); } catch (InterruptedException e) {} System.exit(7); } };
        ex.start();
        Thread.sleep(5000);
        System.out.println("não deveria chegar");
    }
}
