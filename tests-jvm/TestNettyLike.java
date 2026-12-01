import java.util.*; import java.util.concurrent.*; import java.util.concurrent.atomic.*; import java.nio.channels.*; import java.nio.channels.spi.*;
public class TestNettyLike {
    static class Loop implements Runnable {
        volatile int state = 0; volatile Thread thread; final Queue<Runnable> taskQueue = new LinkedBlockingQueue<Runnable>();
        final Queue<Delayed2> delayed = new PriorityQueue<Delayed2>(); final ThreadFactory tf = Executors.defaultThreadFactory();
        static final AtomicIntegerFieldUpdater<Loop> ST = AtomicIntegerFieldUpdater.newUpdater(Loop.class, "state");
        final Thread t;
        Loop() { t = tf.newThread(this); t.setName("Loop-1"); t.setDaemon(true); }
        void execute(Runnable r) { taskQueue.add(r); if (ST.compareAndSet(this, 0, 1)) { thread = t; t.start(); } }
        public void run() {
            for (;;) {
                Runnable task;
                try { BlockingQueue<Runnable> q = (BlockingQueue<Runnable>) taskQueue; task = q.take(); } catch (InterruptedException e) { return; }
                task.run();
            }
        }
    }
    static class Delayed2 implements Comparable<Delayed2> { long t; Delayed2(long t) { this.t = t; } public int compareTo(Delayed2 o) { return Long.compare(t, o.t); } }
    static class Promise { boolean done; Object val; synchronized void set(Object v) { val = v; done = true; notifyAll(); } synchronized Object await() throws InterruptedException { while (!done) wait(); return val; } }
    public static void main(String[] a) throws Exception {
        Loop l = new Loop();
        final Promise p = new Promise();
        final Thread[] who = new Thread[1];
        l.execute(new Runnable() { public void run() { who[0] = Thread.currentThread(); p.set("hello from " + Thread.currentThread().getName()); } });
        System.out.println(p.await() + " daemon=" + who[0].isDaemon() + " state=" + l.state + " thread==who " + (l.thread == who[0]));
        for (int i = 0; i < 3; i++) { final int k = i; l.execute(new Runnable() { public void run() { System.out.println("task " + k); } }); }
        Thread.sleep(50);
        PriorityQueue<Delayed2> pq = new PriorityQueue<Delayed2>(); pq.add(new Delayed2(5)); pq.add(new Delayed2(2)); pq.add(new Delayed2(9));
        System.out.println("peek=" + pq.peek().t + " poll=" + pq.poll().t + " size=" + pq.size());
        PriorityQueue<Integer> rev = new PriorityQueue<Integer>(4, Collections.reverseOrder()); rev.add(1); rev.add(7); rev.add(3); System.out.println("rev=" + rev.poll());
        Selector sel = SelectorProvider.provider().openSelector(); System.out.println("selector open=" + sel.isOpen() + " keys=" + sel.selectedKeys().size() + " sel=" + sel.select(10));
        Callable<String> c = Executors.callable(new Runnable() { public void run() { System.out.println("callable ran"); } }, "res"); System.out.println(c.call());
        System.out.println("pkg=" + TestNettyLike.class.getPackage() + " cn=" + Loop.class.getCanonicalName());
        System.out.println("fim");
    }
}
