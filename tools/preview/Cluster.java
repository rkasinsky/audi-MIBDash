package local.mibdash;

import java.awt.*;
import java.awt.geom.*;
import java.awt.image.BufferedImage;
import static java.lang.Math.*;

/** Decorative dial surround for the README. Only the central image is MIBDash. */
final class Cluster {
    static final int W=1016, H=382, CX=129, CY=216;
    static final Color RED=new Color(0xff304b), WHITE=new Color(0xf7faff);
    static final Color STEEL=new Color(0x93a3b9), INK=new Color(0x090c11);
    private final BufferedImage panel=new BufferedImage(W,H,BufferedImage.TYPE_INT_RGB);
    private final BufferedImage compact=new BufferedImage(480,334,BufferedImage.TYPE_INT_RGB);
    private final BufferedImage out=new BufferedImage(W,H,BufferedImage.TYPE_INT_RGB);

    private static Graphics2D paint(BufferedImage image) {
        Graphics2D g=image.createGraphics();
        g.setRenderingHint(RenderingHints.KEY_ANTIALIASING,RenderingHints.VALUE_ANTIALIAS_ON);
        g.setRenderingHint(RenderingHints.KEY_TEXT_ANTIALIASING,RenderingHints.VALUE_TEXT_ANTIALIAS_ON);
        return g;
    }

    private static void label(Graphics2D g,String s,int x,int y,int size,Color c) {
        g.setColor(c);
        g.setFont(new Font("SansSerif",Font.BOLD,size));
        FontMetrics f=g.getFontMetrics();
        g.drawString(s,x-f.stringWidth(s)/2,y+(f.getAscent()-f.getDescent())/2);
    }

    private static void disc(Graphics2D g,int r,Paint p) {
        g.setPaint(p);
        g.fillOval(-r,-r,2*r,2*r);
    }

    private static double degrees(double fraction) { return -225+270*fraction; }

    private static void dial(Graphics2D canvas,int x,boolean tach) {
        Graphics2D g=(Graphics2D)canvas.create();
        g.translate(x,CY);
        disc(g,125,new Color(0x020305));
        disc(g,123,new GradientPaint(0,-123,new Color(0xa2aec0),0,123,new Color(0x252e38)));
        disc(g,121,new Color(0x10141c));
        disc(g,117,new Color(0x424e5d));
        disc(g,116,new RadialGradientPaint(0,0,116,new float[]{0,.75f,1},
                new Color[]{new Color(0x212731),new Color(0x080a10),new Color(0x171d25)}));
        g.setStroke(new BasicStroke(4));
        g.setColor(new Color(0x313a46));
        g.drawArc(-102,-102,204,204,225,-270);
        if(tach) {
            g.setColor(new Color(0xbb132c));
            g.drawArc(-102,-102,204,204,6,-51);
        }
        int top=tach?8:12, scale=tach?5:2;
        for(int i=0;i<=top*scale;i++) {
            boolean major=i%scale==0;
            double a=toRadians(degrees((double)i/(top*scale)));
            double dx=cos(a),dy=sin(a);
            Color c=(tach && i>=33)?RED:major?WHITE:STEEL;
            g.setColor(c);
            g.setStroke(new BasicStroke(major?3f:1.25f,BasicStroke.CAP_BUTT,BasicStroke.JOIN_MITER));
            int inner=major?94:104;
            g.draw(new Line2D.Double(dx*inner,dy*inner,dx*112,dy*112));
            if(major)label(g,""+(i/scale*(tach?1:20)),(int)round(dx*78),(int)round(dy*78),tach?20:13,c);
        }
        label(g,tach?"×1000 rpm":"km/h",0,92,11,STEEL);
        g.dispose();
    }

    Cluster() {
        Graphics2D g=paint(panel);
        g.setPaint(new GradientPaint(0,0,new Color(0x141922),0,H,new Color(0x06080c)));
        g.fillRect(0,0,W,H);
        g.setColor(new Color(0x1c222b));
        for(int x=0;x<W+200;x+=15)g.drawLine(x,0,x-42,70);
        g.setPaint(new GradientPaint(240,0,new Color(0x141922, true),370,0,new Color(0x131820)));
        g.fillRect(240,0,130,69);
        g.setPaint(new GradientPaint(W-240,0,new Color(0x141922, true),W-370,0,new Color(0x131820)));
        g.fillRect(W-370,0,130,69);
        g.setColor(new Color(0x131820));
        g.fillRect(370,0,W-740,69);
        g.setColor(new Color(0x343e4c));
        g.drawLine(18,69,W-19,69);
        g.setColor(RED);
        g.fillRect(W/2-36,68,72,3);
        g.fillPolygon(new int[]{376,400,390,366},new int[]{23,23,45,45},4);
        g.fillPolygon(new int[]{404,412,402,394},new int[]{23,23,45,45},4);
        label(g,"MIBDash",499,33,34,WHITE);
        label(g,"CREC",620,36,21,RED);
        label(g,"M I B 2    H I G H",CX,35,13,STEEL);
        label(g,"E S P 3 2 - C 3",W-CX,35,13,STEEL);
        g.setColor(new Color(0x36404d));
        g.drawRoundRect(254,78,508,276,16,16);
        g.setColor(Color.BLACK);
        g.fillRoundRect(255,79,506,275,16,16);
        Graphics2D h=paint(compact);
        h.drawImage(panel,-268,0,null);
        h.dispose();
        dial(g,CX,true);
        dial(g,W-CX,false);
        g.dispose();
    }

    private static void needle(Graphics2D canvas,int x,double ratio,int number) {
        Graphics2D g=(Graphics2D)canvas.create();
        g.translate(x,CY);
        double a=toRadians(degrees(ratio));
        g.rotate(a);
        g.setColor(new Color(255,20,40,28));
        g.fillPolygon(new int[]{0,114,114,0},new int[]{-8,-3,3,8},4);
        g.setColor(RED);
        g.fillPolygon(new int[]{0,112,112,0},new int[]{-4,-1,1,4},4);
        g.setColor(new Color(0xff8a92));
        g.draw(new Line2D.Double(34,-2.7,111,-0.5));
        g.rotate(-a);
        disc(g,39,new Color(0x030508));
        disc(g,37,new Color(0x414b58));
        disc(g,36,new Color(0x111620));
        label(g,String.valueOf(number),0,-1,x==CX?20:26,WHITE);
        g.dispose();
    }

    BufferedImage closeup(BufferedImage screen) {
        Graphics2D g=paint(compact);
        g.drawImage(screen,0,72,null);
        g.dispose();
        return compact;
    }

    BufferedImage frame(BufferedImage screen,int rpm,int speed,double needleRpm,double needleSpeed) {
        Graphics2D g=paint(out);
        g.drawImage(panel,0,0,null);
        g.drawImage(screen,268,85,null);
        needle(g,CX,needleRpm/8000.,rpm);
        needle(g,W-CX,needleSpeed/240.,speed);
        g.dispose();
        return out;
    }
}
