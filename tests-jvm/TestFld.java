import java.lang.reflect.*;
import java.util.*;
public class TestFld {
    public static final int KEY_A = 30, KEY_B = 48, KEY_CWIN = 7;
    public static final String NAME = "kb";
    public static final long BIG = 1L << 40;
    public static final double PI2 = 6.28;
    public static int counter = 5;
    private int priv = 3;
    public String label = "x";
    static class Sub extends TestFld { public int extra = 9; }
    public static void main(String[] a) throws Exception {
        Field[] fields = TestFld.class.getFields();
        String[] names = new String[256]; Map<String, Integer> map = new HashMap<String, Integer>();
        for (Field f : fields) {
            if (Modifier.isStatic(f.getModifiers()) && Modifier.isPublic(f.getModifiers()) && Modifier.isFinal(f.getModifiers()) && f.getType().equals(int.class) && f.getName().startsWith("KEY_") && !f.getName().endsWith("WIN")) {
                int key = f.getInt(null); String nm = f.getName().substring(4); names[key] = nm; map.put(nm, key);
            }
        }
        System.out.println(names[30] + " " + names[48] + " " + names[7] + " " + map.get("A") + " " + fields.length);
        Field fn = TestFld.class.getField("NAME"); System.out.println(fn.get(null) + " " + fn.getType() + " " + fn);
        System.out.println(TestFld.class.getField("BIG").getLong(null) + " " + TestFld.class.getField("PI2").getDouble(null));
        Field fc = TestFld.class.getField("counter"); fc.setInt(null, 42); System.out.println(counter + " " + fc.get(null));
        TestFld t = new TestFld(); Field fp = TestFld.class.getDeclaredField("priv"); fp.setAccessible(true); fp.set(t, 11); System.out.println(fp.getInt(t) + " " + fp.getName() + " " + Modifier.isPrivate(fp.getModifiers()));
        Field fl = TestFld.class.getField("label"); fl.set(t, "hello"); System.out.println(t.label + " " + fl.get(t) + " " + fl.getDeclaringClass().getSimpleName());
        System.out.println(Sub.class.getFields().length + " " + Sub.class.getDeclaredFields().length);
        try { TestFld.class.getField("nope"); } catch (NoSuchFieldException e) { System.out.println("NSFE " + e.getMessage()); }
    }
}
