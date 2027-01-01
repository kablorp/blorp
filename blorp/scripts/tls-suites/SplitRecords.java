// SplitRecords CACHE.ser -- corrects one answer of TLS-Anvil's cached scan of a client. Its probe for handshake messages
// that are split across records speaks TLS 1.2, so a client of TLS 1.3 alone always gets "no", and every test then uses
// whole records. Says yes, with one byte as the shortest record that the client takes.
import de.rub.nds.scanner.core.probe.AnalyzedProperty;
import de.rub.nds.scanner.core.probe.result.*;
import de.rub.nds.tlsscanner.core.constants.TlsAnalyzedProperty;
import java.io.*;
import java.lang.reflect.Field;
import java.util.HashMap;
import java.util.Map;

public class SplitRecords {
    public static void main(String[] arguments) throws Exception {
        Object scan;
        try (ObjectInputStream in = new ObjectInputStream(new FileInputStream(arguments[0]))) { scan = in.readObject(); }
        Field field = null;
        for (Class<?> c = scan.getClass(); c != null && field == null; c = c.getSuperclass())
            for (Field f : c.getDeclaredFields()) if (f.getName().equals("resultMap")) field = f;
        field.setAccessible(true);
        @SuppressWarnings("unchecked")
        Map<AnalyzedProperty, TestResult> results = new HashMap<>((Map<AnalyzedProperty, TestResult>) field.get(scan));
        System.out.println(scan.getClass() + ": " + results.get(TlsAnalyzedProperty.SUPPORTS_RECORD_FRAGMENTATION) + ", "
            + results.get(TlsAnalyzedProperty.MIN_RECORD_LENGTH));
        results.put(TlsAnalyzedProperty.SUPPORTS_RECORD_FRAGMENTATION, TestResults.TRUE);
        results.put(TlsAnalyzedProperty.MIN_RECORD_LENGTH, new IntegerResult(TlsAnalyzedProperty.MIN_RECORD_LENGTH, 1));
        field.set(scan, results);
        try (ObjectOutputStream out = new ObjectOutputStream(new FileOutputStream(arguments[0]))) { out.writeObject(scan); }
    }
}
