import org.lwjgl.opengl.*;
import org.lwjgl.input.*;

public class TestDisplay {
    public static void main(String[] a) throws Exception {
        System.out.println("LWJGL " + org.lwjgl.Sys.getVersion());
        Display.setDisplayMode(new DisplayMode(854, 480));
        Display.setTitle("Teste");
        Display.create();
        System.out.println("criada: " + Display.isCreated() + " " + Display.getWidth() + "x" + Display.getHeight());
        System.out.println("GL: " + GL11.glGetString(GL11.GL_VERSION));
        GL11.glClearColor(0f, 0f, 0f, 1f);
        GL11.glClear(GL11.GL_COLOR_BUFFER_BIT);
        Keyboard.create();
        Mouse.create();
        for (int i = 0; i < 3; i++) {
            Display.update();
            Keyboard.poll();
            Mouse.poll();
            while (Keyboard.next())
                System.out.println("tecla " + Keyboard.getEventKey() + " " + Keyboard.getKeyName(Keyboard.getEventKey()) + " estado=" + Keyboard.getEventKeyState() + " char=" + (int) Keyboard.getEventCharacter());
            while (Mouse.next())
                System.out.println("mouse b=" + Mouse.getEventButton() + " s=" + Mouse.getEventButtonState() + " x=" + Mouse.getEventX() + " y=" + Mouse.getEventY() + " dw=" + Mouse.getEventDWheel());
            System.out.println("poll " + i + ": A=" + Keyboard.isKeyDown(Keyboard.KEY_A) + " esq=" + Mouse.isButtonDown(0) + " x=" + Mouse.getX() + " y=" + Mouse.getY());
        }
        Display.destroy();
        System.out.println("fim: " + Display.isCreated());
    }
}
