// Report every contiguous memory range that is NOT part of a function body,
// with its size, a hex/ASCII preview, and any code that references an address
// inside it.
//
// This is the systematic way to find data tables in a ROM whose functions are
// otherwise recovered: the phoneme/parameter tables live exactly in these gaps,
// and the reference column tells you which routine consumes them.
//
// Usage: Unclaimed.java <outFile> [minSizeHex]
//@category MSX

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class Unclaimed extends GhidraScript {

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            println("usage: Unclaimed <outFile> [minSizeHex]");
            return;
        }
        File outFile = new File(args[0]);
        outFile.getParentFile().mkdirs();
        int minSize = args.length > 1
                ? Integer.parseInt(args[1].replace("0x", ""), 16) : 16;

        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        Listing listing = currentProgram.getListing();

        // index every reference by target so we can answer "who points into this gap"
        Map<Long, List<String>> refs = new HashMap<>();
        ReferenceIterator all = currentProgram.getReferenceManager().getReferenceIterator(
                currentProgram.getMinAddress());
        while (all.hasNext()) {
            Reference r = all.next();
            long to = r.getToAddress().getOffset();
            Function f = fm.getFunctionContaining(r.getFromAddress());
            refs.computeIfAbsent(to, k -> new ArrayList<>())
                .add((f != null ? f.getName() : "?") + "@"
                     + r.getFromAddress() + " " + r.getReferenceType());
        }

        PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(outFile), "UTF-8"));
        pw.println("# unclaimed memory ranges (not inside any function body)");
        pw.println("# minSize = " + minSize);
        pw.println("program = " + currentProgram.getName()
                   + "  functions = " + fm.getFunctionCount());

        Address a = currentProgram.getMinAddress();
        Address end = currentProgram.getMaxAddress();
        int ranges = 0;
        while (a != null && a.compareTo(end) <= 0) {
            if (fm.getFunctionContaining(a) != null) { a = a.add(1); continue; }

            Address start = a;
            Address cur = a;
            while (cur != null && cur.compareTo(end) <= 0
                   && fm.getFunctionContaining(cur) == null) {
                cur = cur.add(1);
            }
            long size = cur.getOffset() - start.getOffset();
            if (size >= minSize) {
                ranges++;
                pw.printf("%n=== 0x%04x .. 0x%04x  (%d bytes, 0x%x) ===%n",
                        start.getOffset(), cur.getOffset() - 1, size, size);

                TreeSet<Long> inside = new TreeSet<>();
                for (long off = start.getOffset(); off < cur.getOffset(); off++) {
                    if (refs.containsKey(off)) inside.add(off);
                }
                if (!inside.isEmpty()) {
                    pw.println("  referenced:");
                    int shown = 0;
                    for (Long off : inside) {
                        for (String s : refs.get(off)) {
                            if (shown++ > 12) { pw.println("    ..."); break; }
                            pw.printf("    0x%04x <- %s%n", off, s);
                        }
                        if (shown > 12) break;
                    }
                } else {
                    pw.println("  referenced: (none)");
                }

                // preview: first 96 bytes
                StringBuilder hex = new StringBuilder("  ");
                StringBuilder asc = new StringBuilder("  ");
                for (int k = 0; k < 96 && start.add(k).compareTo(cur) < 0; k++) {
                    int v = mem.getByte(start.add(k)) & 0xff;
                    hex.append(String.format("%02X ", v));
                    asc.append(v >= 0x20 && v < 0x7f ? (char) v : '.');
                    if (k % 16 == 15) {
                        pw.println(hex + " " + asc);
                        hex = new StringBuilder("  ");
                        asc = new StringBuilder("  ");
                    }
                }
                if (hex.length() > 2) pw.println(hex + " " + asc);
            }
            a = cur;
        }
        pw.close();
        println("wrote " + outFile.getPath() + "  ranges=" + ranges);
    }
}
