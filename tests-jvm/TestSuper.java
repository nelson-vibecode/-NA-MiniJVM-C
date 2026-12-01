import java.util.*;
public class TestSuper {
 static class U { final String n; U(String n){this.n=n;} @Override public int hashCode(){ return super.hashCode(); } @Override public boolean equals(Object o){ return super.equals(o); } @Override public String toString(){ return super.toString().startsWith("TestSuper$U@")?"ok:"+n:"bad"; } }
 public static void main(String[] a){ U x=new U("a"), y=new U("b"); Map<U,Integer> m=new HashMap<>(); m.put(x,1); m.put(y,2);
  System.out.println(m.get(x)+" "+m.get(y)+" "+x.equals(y)+" "+x.equals(x)+" "+x+" "+(x.hashCode()==x.hashCode())); } }
