package local.mibdash;

import java.awt.image.BufferedImage;
import java.io.File;
import java.lang.reflect.Method;
import java.util.Locale;
import javax.imageio.ImageIO;
import javax.swing.JPanel;

/** Run only against the simulator. Each row is a synthetic telemetry sample. */
public final class Tour {
    private static final int STEP=50;
    private static final int[] PAGES={Screen.CAR_SPORT,Screen.CAR_DPF,Screen.CAR_START,
                                      Screen.CAR_STATS,Screen.CAR_ENGINE};
    // km/h, rpm, boost (cbar), rail (bar), flow (0.1 L/h)
    private static final int[][][] SAMPLES={
        {{86,3640,72,142,272},{86,3640,72,142,272},{89,3760,84,153,314},
         {92,3890,91,165,346},{95,4020,98,174,375},{98,4150,94,169,352},
         {100,4230,78,154,298},{101,3380,42,126,224},{102,3100,18,106,176},
         {102,2770,-18,85,112},{102,2630,-38,76,91}},
        {{102,2630,-38,76,91},{102,2650,-22,83,106},{103,2730,6,97,127},
         {104,2810,23,112,148},{105,2890,35,128,164},{106,2960,42,139,181},
         {106,2960,36,134,168},{106,2570,12,115,141},{105,2180,-17,95,105},
         {104,2070,-33,81,93}},
        {{104,2070,-33,81,93},{103,2040,-32,82,93},{102,2020,-33,83,88},
         {102,2010,-37,84,86},{101,1990,-38,80,82},{100,1970,-39,80,82}},
        {{100,1970,-39,80,82},{100,1970,-35,84,88},{101,1990,-23,88,108},
         {102,2010,-10,94,131},{103,2030,-5,98,148},{104,2050,-16,90,127},
         {104,2050,-28,88,102},{103,2030,-38,81,88},{102,2010,-45,76,74}},
        {{102,2010,-45,76,74},{101,1990,-53,69,57},{99,1950,-61,61,42},
         {96,1880,-65,58,29},{93,1820,-68,53,19},{90,1780,-66,56,25},
         {87,1740,-51,72,56},{86,2280,-16,95,97},{86,3150,35,117,189},
         {86,3640,72,142,272}}
    };

    private final Cluster cluster=new Cluster();
    private final File dir;
    private final Method parse;
    private final Screen screen;
    private long start;
    private int frame, seq;

    private Tour(File output) throws Exception {
        dir=output;
        Sim.view=new JPanel();
        parse=Obd.class.getDeclaredMethod("parseAt",String.class,String.class,long.class);
        parse.setAccessible(true);
        screen=Screen.load();
        Settings.set(Settings.SKIN,2);
        Settings.set(Settings.LANG,1);
        // Seed ATF history so TEMPS can display a real one-minute difference.
        long now=System.currentTimeMillis();
        for(int j=0;j<30;j++) feed("gbx="+(86+j/10),now-60000L+2000L*j);
    }

    private void feed(String fields,long now) throws Exception {
        parse.invoke(null,"CMD1 sid=42 n="+(++seq)+" "+fields,"demo",now);
    }

    private void sample(int[] v) throws Exception {
        int boost=v[2], target=boost>55?850:boost>15?940:1000;
        int correction=boost>55?18+(boost-72)/4:boost>5?9:0;
        int temp=34+Math.max(0,boost)/30;
        feed("full=1 spd="+v[0]+" rpm="+v[1]+" bstc="+boost+" rail="+v[3]+" fuel="+v[4]+
             " oil=97 cool=92 gbx=89 tcu=86 diff=41 iat="+(temp-1)+" iat2="+temp+
             " airp=129 airt=31 volt=1420 lvl=2 lvlmax=5 clutch="+(boost>0?1:0)+
             " knk="+(-correction)+" k1=0 k2="+(-correction/3)+" k3="+(-correction)+
             " k4="+(-correction/2)+" k5=0 k6="+(-correction*2/3)+
             " lam="+(target+4)+" lam2="+(target+9)+" lreq="+target,System.currentTimeMillis());
        Trip.parse("TRIP1 sid=42 id=42 time=1800 dist=50000 fuel=5100","demo");
    }

    private void capture(int[] from,int[] v,int step) throws Exception {
        Sim.grab();
        BufferedImage display=Sim.img.getSubimage(160,0,480,262);
        String name=String.format(Locale.ROOT,"%04d.png",frame++);
        ImageIO.write(cluster.closeup(display),"png",new File(dir,"screen/"+name));
        // The simulated needles catch up to the latest reading in 300 ms.
        double u=Math.min(1,(step+1)/6.0);
        double t=u*u*(3-2*u);
        double rpm=from[1]+(v[1]-from[1])*t;
        double speed=from[0]+(v[0]-from[0])*t;
        ImageIO.write(cluster.frame(display,v[1],v[0],rpm,speed),"png",new File(dir,"full/"+name));
    }

    private void tick() throws InterruptedException {
        long wait=start+STEP*frame-System.currentTimeMillis();
        if(wait>0)Thread.sleep(wait);
    }

    private void play() throws Exception {
        sample(SAMPLES[0][0]);
        screen.picture(Screen.ENGINE,PAGES[0],true);
        int[] last=SAMPLES[0][0];
        capture(last,last,0);
        start=System.currentTimeMillis()-STEP;
        for(int p=0;p<PAGES.length;p++) {
            int hold=PAGES[p]==Screen.CAR_STATS?12:8;
            for(int[] v:SAMPLES[p]) {
                for(int i=0;i<hold;i++) {
                    tick();
                    if(i==0)sample(v);
                    screen.picture(Screen.ENGINE,PAGES[p],false);
                    capture(last,v,i);
                }
                last=v;
            }
            int next=(p+1)%PAGES.length;
            sample(SAMPLES[next][0]);
            if(!screen.slideStart(Screen.ENGINE,PAGES[next],1))throw new AssertionError();
            while(screen.slideNext()>=0) {
                tick();
                capture(last,last,0);
            }
        }
    }

    public static void main(String[] args) throws Exception {
        if(Root.R==null)throw new IllegalStateException("Use an isolated simulator root");
        new Tour(new File(args[0])).play();
    }
}
