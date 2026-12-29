package local.mibdash;
import java.io.*;
import java.util.Arrays;
import javax.swing.JPanel;
final class BenchTime { static long now=1700000000000L; }

public class Soak {
    static long base=BenchTime.now;
    static int[] pages={-1,Screen.CAR_SPORT,Screen.CAR_STATS,Screen.CAR_ENGINE,Screen.CAR_DPF,Screen.CAR_START};
    static long[] out=new long[6];
    static int noLink, recover, duplicates, blackout;
    static void checkLoss() {
        assert !Obd.linkAlive();
        int[] totals=new int[3];
        Trip.liveTotals(totals);
        assert totals[0]==Trip.NONE && totals[1]==Trip.NONE;
        noLink++;
    }
    public static void main(String[] args) throws Exception {
        String mode=args.length>1 ? args[1] : "soak";
        boolean individual=mode.startsWith("obd") || mode.startsWith("cdud");
        boolean partial=mode.endsWith("Partial");
        if(Root.R==null)throw new AssertionError("simulator required");
        Sim.view=new JPanel();
        Screen screen=Screen.load();
        Settings.set(Settings.SKIN,2);
        Settings.set(Settings.LANG,1);
        int frames=0, samples=0, trips=0, ignoredTrips=0, steps=0, disc=0, lastDist=-1, lastFuel=-1;
        long last=0, nextLoss=90000, until=0;
        boolean missing=false;
        String previous=null;
        int[] totals=new int[3];
        try(BufferedReader in=new BufferedReader(new FileReader(args[0]))) {
            for(String line;(line=in.readLine())!=null;){
                int split=line.indexOf(' ');
                long elapsed=Long.parseLong(line.substring(0,split));
                int page=line.charAt(split+1)-'0';
                String packet=line.substring(split+3);
                BenchTime.now=base+elapsed;
                if(elapsed>=nextLoss) {
                    until=elapsed+8000;nextLoss+=180000;blackout++;
                }
                if(elapsed<until){
                    if(elapsed>until-3200) {checkLoss();missing=true;}
                    continue;
                }
                if(packet.startsWith("CMD1 ")){
                    boolean ok=Obd.handlePacket(packet,"sim");
                    assert ok : packet;
                    if(packet.contains("disc=1")){
                        disc++;
                        checkLoss();
                        assert Obd.get(Obd.SPD)==Trip.NONE;
                        missing=true;previous=null;
                    }else{
                        assert Obd.linkAlive();
                        if(individual) {
                            assert Obd.get(Obd.RAIL)==Trip.NONE && Obd.get(Obd.KNK)==Trip.NONE;
                            if(partial) assert Obd.get(Obd.FUEL)==Trip.NONE && Obd.get(Obd.OIL)==Trip.NONE;
                            if(!mode.endsWith("4g")) assert Obd.get(Obd.GBX)==Trip.NONE;
                        }
                        if(missing){recover++;missing=false;}
                        samples++;
                        if(samples%97==0 && previous!=null) {
                            int before=Obd.packets();
                            assert !Obd.handlePacket(previous,"sim");
                            assert before==Obd.packets();
                            duplicates++;
                        }
                        previous=packet;
                    }
                } else if(packet.startsWith("TRIP1 ")){
                    if(!Obd.handlePacket(packet,"sim")){
                        ignoredTrips++;
                        boolean owner=Obd.acceptsTrip("esp32c3-fixture",Long.parseLong(packet.split("sid=")[1].split(" ")[0]));
                        // A trip packet can be the first packet after a simulated Wi-Fi gap.
                        if(owner)throw new AssertionError("unexpected TRIP rejection");
                        continue;
                    }
                    trips++;
                    Trip.liveTotals(totals);
                    if(totals[0]!=Trip.NONE) {
                        assert totals[0]>=lastDist;
                        lastDist=totals[0];
                        if(totals[1]!=Trip.NONE) {
                            assert totals[1]>=lastFuel;
                            lastFuel=totals[1];
                        }
                    }
                } else throw new AssertionError(packet);
                if(page>0 && elapsed-last>=4000L) {
                    int size=screen.picture(Screen.ENGINE,pages[page],true);
                    assert size>0 && size<=screen.out().length;
                    out[page]++;
                    frames++;last=elapsed;
                }
                if(++steps%50000==0)System.out.println("h="+elapsed/3600000+" samples="+samples+" frames="+frames+" disc="+disc);
            }
        }
        assert samples>0 && trips>0 && lastDist>0 && (partial ? lastFuel==-1 : lastFuel>0);
        assert noLink>0 && recover>0 && blackout>0 && (individual ? disc==0 : disc>0) && duplicates>0;
        for (int i=1;i<6;i++)assert out[i]>50;
        System.out.println(mode+" seconds="+((BenchTime.now-base)/1000)+" cmd="+samples+" trips="+trips+
            " unmatchedTrips="+ignoredTrips+" screenFrames="+frames+" pages="+Arrays.toString(out)+
            " bleDisconnects="+disc+" wifiGaps="+blackout+" lossChecks="+noLink+
            " recoveries="+recover+" oldSeqRejected="+duplicates+" metres="+lastDist+" ml="+lastFuel);
    }
}
