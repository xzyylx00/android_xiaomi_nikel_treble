/*
 * nikel consumer IR - framework-path smoke test.
 *
 * Calls the system_server ConsumerIrService (android.hardware.IConsumerIrService)
 * through reflection, so it exercises the whole path:
 *
 *   app process -> system_server -> android.hardware.ir.IConsumerIr/default
 *               -> /dev/irtx -> GPIO137
 *
 * Reflection is used deliberately: IConsumerIrService is a hidden system API
 * and its signature is not in the public SDK.  On LineageOS 22.2 / Android 15
 * it is:
 *
 *   boolean hasIrEmitter()
 *   void transmit(String packageName, int carrierFrequency, int[] pattern)
 *   void transmitLong(String packageName, int carrierFrequency, int[] pattern)
 *   int[] getCarrierFrequencies()
 *
 * Build (host, no Android SDK jar needed):
 *   javac -source 8 -target 8 -d classes IrFwTest.java
 *   d8 --min-api 30 --output . classes/IrFwTest.class
 *
 * Run (device, root):
 *   adb push classes.dex /data/local/tmp/irfw/classes.dex
 *   adb shell 'CLASSPATH=/data/local/tmp/irfw/classes.dex \
 *       app_process /system/bin IrFwTest 38000'
 *
 * Cross-check with:
 *   cat /sys/devices/platform/nikel-irtx/last_transmit
 *   devmem 0x10005410   # GPIO137 mode nibble must be 0
 *   devmem 0x10005140   # GPIO137 out bit 9 must be 0 (LED off)
 */
import java.lang.reflect.Method;

public class IrFwTest {
    public static void main(String[] args) throws Exception {
        int hz = args.length > 0 ? Integer.parseInt(args[0]) : 38000;

        Class<?> sm = Class.forName("android.os.ServiceManager");
        Object binder = sm.getMethod("getService", String.class).invoke(null, "consumer_ir");
        if (binder == null) {
            System.out.println("FAIL: consumer_ir service not found");
            return;
        }
        Class<?> ibinder = Class.forName("android.os.IBinder");
        Class<?> stub = Class.forName("android.hardware.IConsumerIrService$Stub");
        Object svc = stub.getMethod("asInterface", ibinder).invoke(null, binder);

        Method has = svc.getClass().getMethod("hasIrEmitter");
        System.out.println("hasIrEmitter=" + has.invoke(svc));

        // NEC "power": 9 ms mark, 4.5 ms space, 32 LSB-first bits, stop mark.
        int[] pattern = new int[67];
        pattern[0] = 9000;
        pattern[1] = 4500;
        long code = 0x20DF10EFL;
        for (int i = 0; i < 32; i++) {
            pattern[2 + i * 2] = 560;
            pattern[3 + i * 2] = ((code >> i) & 1) != 0 ? 1690 : 560;
        }
        pattern[66] = 560;

        Method transmit = svc.getClass().getMethod("transmit", String.class, int.class,
                int[].class);
        long t0 = System.nanoTime();
        transmit.invoke(svc, "com.android.shell", hz, pattern);
        System.out.println("OK: framework transmit(" + hz + " Hz, " + pattern.length
                + " entries) in " + ((System.nanoTime() - t0) / 1000) + " us");
    }
}
