public class Shadow {
    static class Block { String b = "fire"; int[] arr() { return null; } String sup() { return b; } }
    static class Fire extends Block { int[] b = new int[8]; void set(int i) { b[i] = i * 2; } int get(int i) { return b[i]; } }
    static class Sub extends Fire { String b = "sub"; String subb() { return b; } }
    public static void main(String[] a) {
        Sub s = new Sub();
        s.set(5);
        System.out.println(s.get(5) + " " + s.sup() + " " + s.subb() + " " + ((Fire) s).b.length + " " + ((Block) s).b);
    }
}
