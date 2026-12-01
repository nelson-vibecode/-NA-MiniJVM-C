public class TestSoe { static int f(int x){ return f(x+1)+1; } public static void main(String[] a){ try{ f(0);}catch(StackOverflowError e){ System.out.println("soe ok"); } } }
