package local.mibdash;

import java.io.File;
import java.lang.reflect.Method;
import javax.imageio.ImageIO;
import javax.swing.JPanel;

/** Render the actual simulator framebuffer using only deterministic demo data. */
public final class Render {
    private static final String DRIVE =
        "spd=102 rpm=2220 bstc=-22 fuel=88 oil=94 cool=90 gbx=76 tcu=72 iat=30 iat2=32" +
        " diff=45 rail=84 volt=1410 knk=0 airp=121 airt=36 lvl=2 lvlmax=5";

    public static void main(String[] args) throws Exception {
        if (Root.R == null) throw new IllegalStateException("Use an isolated simulator root");
        Sim.view = new JPanel();
        Method parse = Obd.class.getDeclaredMethod("parse", String.class, String.class);
        parse.setAccessible(true);
        Method parseAt = Obd.class.getDeclaredMethod("parseAt", String.class, String.class, long.class);
        parseAt.setAccessible(true);
        int[] pages = {Screen.CAR_START, Screen.CAR_STATS, Screen.CAR_ENGINE,
                       Screen.CAR_SPORT, Screen.CAR_DPF, Screen.CAR_STATS};
        String[] names = {"start", "highway", "engine", "sport", "air", "air-warning"};
        String[] frames = {
            "spd=0 rpm=950 oil=42 cool=56 gbx=31 diff=21 iat=21 iat2=22 fuel=15 volt=1430",
            DRIVE, DRIVE,
            "spd=86 rpm=4080 bstc=72 fuel=264 oil=97 cool=93 gbx=101 iat=34 iat2=36" +
                " diff=48 rail=128 volt=1400 knk=-18 k1=0 k2=-4 k3=-18 k4=-8 k5=0 k6=-11 lam=854 lam2=861 lreq=850 breq=78 airp=121 airt=38 clutch=1",
            "spd=94 rpm=3200 bstc=36 fuel=160 oil=96 cool=91 gbx=76 iat=33 iat2=34" +
                " diff=48 rail=116 volt=1410 knk=-19 k1=0 k2=-4 k3=-19 k4=-8 k5=0 k6=-11 airp=121 airt=38 clutch=0",
            DRIVE+" airlow=4"
        };
        Screen screen = Screen.load();
        Settings.set(Settings.SKIN,2);
        Settings.set(Settings.LANG,1);
        for (int i = 0; i < pages.length; i++) {
            // Feed the real one-minute calculation with synthetic sample ages.
            long sid = 10+i;
            if (pages[i] == Screen.CAR_ENGINE) {
                long now = System.currentTimeMillis();
                for (int j=0;j<30;j++) {
                    String data = (j%5==0) ? "gbx="+(71+j/6) : "rpm=2100";
                    parseAt.invoke(null, "CMD1 sid="+sid+" n="+(j+1)+" "+data,
                                   "demo", now-60000L+2000L*j);
                }
            }
            parse.invoke(null, "CMD1 sid="+sid+" full=1 n=31 "+frames[i], "demo");
            Trip.parse("TRIP1 sid="+sid+" id="+sid+" time=1800 dist=50000 fuel=5100", "demo");
            screen.picture(Screen.ENGINE, pages[i], true);
            Sim.grab();
            // Only the central 480 pixels of the 800-wide frame hold the instruments.
            ImageIO.write(Sim.img.getSubimage(160, 0, 480, 262), "png",
                          new File(args[0], names[i] + ".png"));
        }
    }
}
