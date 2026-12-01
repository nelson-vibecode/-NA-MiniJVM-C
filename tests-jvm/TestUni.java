import java.util.*;
import java.util.regex.*;
import java.text.NumberFormat;
public class TestUni {
    public static void main(String[] args) {
        String z = "0٠۰߀०";
        System.out.println(z.length() + " " + (int) z.charAt(1) + " " + z.toCharArray().length + " " + z.indexOf('۰') + " " + z.substring(2, 4).length());
        char[] nines = new char[z.length()];
        for (int i = 0; i < nines.length; i++) nines[i] = (char) (z.charAt(i) + 9);
        System.out.println((int) nines[1] + " " + z.hashCode() + " " + "aé".compareTo("ab") + " " + "é".equals("é"));
        StringBuilder sb = new StringBuilder("aé€b");
        System.out.println(sb.length() + " " + (int) sb.charAt(2) + " " + sb.indexOf("b"));
        sb.setCharAt(1, 'e'); sb.deleteCharAt(2); sb.insert(1, "ç");
        System.out.println(sb.toString() + " " + sb.length());
        Pattern p = Pattern.compile("(\\d+)-(\\w+)");
        Matcher m = p.matcher("ab 12-foo, 345-bar x");
        while (m.find()) System.out.println(m.group() + "|" + m.group(1) + "|" + m.group(2) + "|" + m.start() + "|" + m.end());
        System.out.println(Pattern.matches("[a-c]+\\d?", "abca1") + " " + "a1b22c".replaceAll("\\d+", "#") + " " + "x.y.z".replaceFirst("\\.", "-"));
        System.out.println(Arrays.toString("a, b;c  d".split("[,; ]+")) + " " + Arrays.toString("a|b|c".split("\\|")) + " " + Arrays.toString("1,2,,".split(",")));
        System.out.println("hello".matches("h.*o") + " " + Pattern.compile("AB", Pattern.CASE_INSENSITIVE).matcher("xaby").find());
        UUID u = UUID.fromString("123e4567-e89b-12d3-a456-426614174000");
        System.out.println(u + " " + u.getMostSignificantBits() + " " + u.getLeastSignificantBits() + " " + u.equals(UUID.fromString("123E4567-e89b-12d3-a456-426614174000")) + " " + u.version());
        NumberFormat nf = NumberFormat.getIntegerInstance(Locale.US);
        System.out.println(nf.format(1234567) + " " + nf.format(12L) + " " + NumberFormat.getInstance(Locale.US).format(1234.5678));
        try { Pattern.compile("("); } catch (IllegalArgumentException e) { System.out.println("bad pattern"); }
    }
}
