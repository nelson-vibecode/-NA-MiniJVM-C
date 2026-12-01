import java.lang.management.ManagementFactory;
import java.util.*;
public class TestMisc {
    public static void main(String[] a) {
        Runtime.getRuntime().addShutdownHook(new Thread(new Runnable() { public void run() {} }));
        System.out.println(int[].class.getComponentType() + " " + String[].class.getComponentType() + " " + int[][].class.getComponentType() + " " + String.class.getComponentType());
        List<String> l = ManagementFactory.getRuntimeMXBean().getInputArguments();
        System.out.println(l.size());
        StackTraceElement e = new Throwable().getStackTrace()[0];
        System.out.println(e.getFileName() != null && e.getFileName().equals(e.getFileName()));
        try { throw new IllegalStateException("boom"); } catch (Exception ex) { System.out.println("caught " + ex.getMessage()); }
    }
}
