import java.util.*; import java.security.*;
public class TestFast { public static void main(String[] x) throws Exception {
 Random r=new Random(42); long h=0; for(int i=0;i<2000;i++){ h=h*31+r.nextInt()+r.nextInt(100)+Float.floatToRawIntBits(r.nextFloat())+Double.doubleToLongBits(r.nextDouble()); }
 System.out.println(h);
 double s=0; for(int i=0;i<1000;i++){ s+=Math.sqrt(i)+Math.sin(i)+Math.cos(i)+Math.floor(i/3.0)+Math.ceil(i/7.0)+Math.pow(i,0.5)+Math.atan2(i,3)+Math.abs(-i)+Math.max(i,5)+Math.min(i,7)+Math.abs(-1.5f)+Math.max(2L,(long)i); }
 System.out.println(s);
 System.out.println(Float.intBitsToFloat(0x3fc00000)+" "+Double.longBitsToDouble(0x4000000000000000L));
 List<Integer> l=new ArrayList<>(); for(int i=0;i<10;i++) l.add(i*i); int t=0; for(int i=0;i<l.size();i++) t+=l.get(i); System.out.println(t);
 try{ l.get(50);}catch(IndexOutOfBoundsException e){System.out.println("ioobe");}
 KeyPairGenerator g=KeyPairGenerator.getInstance("RSA"); g.initialize(1024); KeyPair kp=g.generateKeyPair();
 System.out.println(kp.getPublic().getEncoded().length>0); System.out.println(kp.getPrivate()!=null);
}}
class TestMore { public static void main(String[] x){
 int[] a={1,3,5,7,9}; System.out.println(java.util.Arrays.binarySearch(a,7)+" "+java.util.Arrays.binarySearch(a,4)+" "+java.util.Arrays.binarySearch(a,1,4,5));
 String[] s={"a","c","e"}; System.out.println(java.util.Arrays.binarySearch(s,"c")+" "+java.util.Arrays.binarySearch(s,"d"));
 java.util.List<Integer> l=new java.util.ArrayList<>(); for(int i=0;i<10;i++) l.add(i); java.util.Collections.shuffle(l,new java.util.Random(5)); System.out.println(l);
 java.util.Properties p=System.getProperties(); p.setProperty("k","v"); System.out.println(p.getProperty("k")+" "+(p.getProperty("java.version")!=null));
 System.out.println(java.awt.GraphicsEnvironment.isHeadless());
}}
