// Find ASCII strings in the program, report their addresses and xrefs.
// Usage: -postScript FindStr.java <outFile> <needle> [<needle>...]
//@category Symbian

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class FindStr extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            println("usage: FindStr <outFile> <needle> ...");
            return;
        }
        PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(args[0], false), "UTF-8"));
        Memory mem = currentProgram.getMemory();
        List<String> needles = new ArrayList<>();
        for (int i = 1; i < args.length; i++) needles.add(args[i]);

        for (String needle : needles) {
            byte[] nb = needle.getBytes("ISO-8859-1");
            Address found = mem.findBytes(currentProgram.getMinAddress(), nb,
                    null, true, monitor);
            int hits = 0;
            while (found != null && hits < 20) {
                hits++;
                pw.println("### \"" + needle + "\" @ " + found
                        + "  (offset " + Long.toHexString(
                            found.getOffset() - currentProgram.getImageBase().getOffset()) + ")");
                // read the full c-string
                StringBuilder sb = new StringBuilder();
                Address a = found;
                for (int k = 0; k < 80; k++) {
                    byte b = mem.getByte(a);
                    if (b == 0) break;
                    sb.append((char) (b & 0xff));
                    a = a.add(1);
                }
                pw.println("    str = " + sb);

                // xrefs from code
                ReferenceIterator it = currentProgram.getReferenceManager()
                        .getReferencesTo(found);
                while (it.hasNext()) {
                    Reference r = it.next();
                    if (!r.getReferenceType().isData()) continue;
                    Address from = r.getFromAddress();
                    Function f = currentProgram.getFunctionManager()
                            .getFunctionContaining(from);
                    pw.println("    ref from " + from
                            + (f != null ? "  in " + f.getName() : ""));
                    // If this is a vtable-ish region, dump nearby pointers
                    dumpWindow(pw, from);
                }
                found = mem.findBytes(found.add(1), nb, null, true, monitor);
            }
            if (hits == 0) pw.println("### \"" + needle + "\" NOT FOUND");
            pw.println();
        }
        pw.close();
    }

    /** Dump the 32 bytes around a data reference that look like a vtable. */
    private void dumpWindow(PrintWriter pw, Address from) {
        Memory mem = currentProgram.getMemory();
        Address start = from.subtract(5 * 4);
        for (int i = 0; i < 16; i++) {
            Address a = start.add(i * 4L);
            if (!mem.contains(a)) break;
            try {
                long v = mem.getInt(a) & 0xffffffffL;
                String mark = (a.equals(from)) ? "  <== class name ptr" : "";
                pw.println(String.format("      [%s] = %08x%s", a, v, mark));
            } catch (Exception e) {
                break;
            }
        }
    }
}
