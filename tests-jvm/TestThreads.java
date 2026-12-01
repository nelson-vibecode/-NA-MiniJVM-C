import java.util.*; import java.util.concurrent.*; import java.util.concurrent.atomic.*; import java.util.concurrent.locks.*;
public class TestThreads {
    static int counter = 0; static final Object LOCK = new Object();
    static synchronized void incS() { counter++; }
    static class W extends Thread { int id; W(int i) { super("w" + i); id = i; } public void run() { for (int k = 0; k < 2000; k++) { synchronized (LOCK) { int c = counter; Thread.yield(); counter = c + 1; } } } }
    static volatile boolean flag = false;
    static class Box { int v; boolean ready; }
    static class Cnt { volatile int n; }
    public static void main(String[] a) throws Exception {
        // 1. start/join + synchronized
        W[] ws = new W[4]; for (int i = 0; i < 4; i++) { ws[i] = new W(i); ws[i].start(); }
        for (W w : ws) w.join();
        System.out.println("sync counter=" + counter + " (esperado 8000)");
        // 2. Runnable + sleep ordering
        final List<String> log = Collections.synchronizedList(new ArrayList<String>());
        Thread t1 = new Thread(new Runnable() { public void run() { try { Thread.sleep(60); } catch (InterruptedException e) {} log.add("t1"); } }, "A");
        Thread t2 = new Thread(new Runnable() { public void run() { try { Thread.sleep(20); } catch (InterruptedException e) {} log.add("t2"); } }, "B");
        t1.start(); t2.start(); t1.join(); t2.join();
        System.out.println("order=" + log + " names=" + t1.getName() + t2.getName() + " alive=" + t1.isAlive());
        // 3. wait/notify producer-consumer
        final Box b = new Box();
        Thread cons = new Thread() { public void run() { synchronized (b) { while (!b.ready) { try { b.wait(); } catch (InterruptedException e) {} } System.out.println("consumer got " + b.v); } } };
        cons.start(); Thread.sleep(30);
        synchronized (b) { b.v = 42; b.ready = true; b.notifyAll(); }
        cons.join();
        // 4. BlockingQueue
        final LinkedBlockingQueue<Integer> q = new LinkedBlockingQueue<Integer>();
        Thread prod = new Thread() { public void run() { for (int i = 0; i < 5; i++) { try { Thread.sleep(5); } catch (InterruptedException e) {} q.add(i * i); } } };
        prod.start(); int sum = 0; for (int i = 0; i < 5; i++) sum += q.take();
        System.out.println("queue sum=" + sum + " poll(timeout)=" + q.poll(20, TimeUnit.MILLISECONDS));
        // 5. interrupt
        final boolean[] intr = new boolean[1];
        Thread sl = new Thread() { public void run() { try { Thread.sleep(10000); } catch (InterruptedException e) { intr[0] = true; } } };
        sl.start(); Thread.sleep(20); sl.interrupt(); sl.join(); System.out.println("interrupted=" + intr[0]);
        // 6. ReentrantLock + Condition
        final ReentrantLock lock = new ReentrantLock(); final Condition cond = lock.newCondition(); final int[] st = new int[1];
        Thread lw = new Thread() { public void run() { lock.lock(); try { while (st[0] == 0) cond.await(); System.out.println("cond ok " + st[0]); } catch (InterruptedException e) {} finally { lock.unlock(); } } };
        lw.start(); Thread.sleep(20); lock.lock(); try { st[0] = 7; cond.signalAll(); } finally { lock.unlock(); } lw.join();
        // 7. ThreadLocal per thread
        final ThreadLocal<Integer> tl = new ThreadLocal<Integer>() { protected Integer initialValue() { return 5; } };
        tl.set(10); final int[] other = new int[1];
        Thread tt = new Thread() { public void run() { other[0] = tl.get(); tl.set(99); } }; tt.start(); tt.join();
        System.out.println("tl main=" + tl.get() + " other=" + other[0]);
        // 8. ExecutorService
        ExecutorService ex = Executors.newFixedThreadPool(3);
        List<Future<Integer>> fs = new ArrayList<Future<Integer>>();
        for (int i = 0; i < 5; i++) { final int k = i; fs.add(ex.submit(new Callable<Integer>() { public Integer call() throws Exception { Thread.sleep(5); return k * 10; } })); }
        int tot = 0; for (Future<Integer> f : fs) tot += f.get(); ex.shutdown();
        System.out.println("exec total=" + tot + " term=" + ex.awaitTermination(1, TimeUnit.SECONDS));
        // 9. PriorityQueue
        PriorityQueue<Integer> pq = new PriorityQueue<Integer>(); pq.add(5); pq.add(1); pq.add(3); pq.offer(2);
        StringBuilder sb = new StringBuilder(); while (!pq.isEmpty()) sb.append(pq.poll()).append(','); System.out.println("pq=" + sb);
        // 10. synchronized static + Thread.currentThread
        Thread[] ts = new Thread[3]; for (int i = 0; i < 3; i++) { ts[i] = new Thread() { public void run() { for (int k = 0; k < 500; k++) incS(); } }; ts[i].start(); }
        for (Thread x : ts) x.join(); System.out.println("static sync=" + counter + " main=" + Thread.currentThread().getName());
        // 11. uncaught exception in thread
        Thread bad = new Thread() { public void run() { throw new IllegalStateException("boom"); } }; bad.start(); bad.join();
        System.out.println("fim");
    }
}
