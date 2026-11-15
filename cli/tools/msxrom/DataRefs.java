// For a set of seed functions, walk the callee closure and report every
// address-valued immediate operand that points OUTSIDE all known function
// bodies. Those are the program's data structures: string tables, parameter
// tables, jump tables that the analyzer did not convert.
//
// This is how you find "the phoneme table" without hand-reading bytes: the
// speech driver's code says LD HL,<table> and this prints the table address,
// its size, and a hex window of its contents.
//
// Usage: DataRefs.java <outFile> <depth> <hexAddr>...
//@category MSX

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.scalar.Scalar;
import java.io.*;
import java.util.*;

public class DataRefs extends GhidraScript {

    private FunctionManager fm;
    private Memory mem;
    private long minAddr, maxAddr;

    private boolean inFunction(Address a) {
        return fm.getFunctionContaining(a) != null;
    }

    /**
     * True when the mnemonic loads a 16-bit address into a register pair.
     * Whitelisting beats blacklisting here: Z80 code is full of 8-bit masks and
     * port numbers that happen to fall inside the image range.
     */
    private boolean isPointerImmediate(Instruction ins) {
        switch (ins.getMnemonicString().toUpperCase()) {
            case "LD": case "JP": case "CALL": case "JR":
                return true;
            default:
                return false;
        }
    }

    /** Collect the callee closure of the seeds, breadth first. */
    private Set<Function> closure(List<Function> seeds, int depth) {
        Set<Function> seen = new LinkedHashSet<>(seeds);
        List<Function> frontier = new ArrayList<>(seeds);
        for (int d = 0; d < depth; d++) {
            List<Function> next = new ArrayList<>();
            for (Function f : frontier) {
                for (Function c : f.getCalledFunctions(monitor)) {
                    if (seen.add(c)) next.add(c);
                }
            }
            if (next.isEmpty()) break;
            frontier = next;
        }
        return seen;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) {
            println("usage: DataRefs <outFile> <depth> <hexAddr>...");
            return;
        }
        File outFile = new File(args[0]);
        outFile.getParentFile().mkdirs();
        int depth = Integer.parseInt(args[1]);

        fm = currentProgram.getFunctionManager();
        mem = currentProgram.getMemory();
        minAddr = currentProgram.getMinAddress().getOffset();
        maxAddr = currentProgram.getMaxAddress().getOffset();

        List<Function> seeds = new ArrayList<>();
        for (int i = 2; i < args.length; i++) {
            long va = Long.parseLong(args[i].replace("0x", ""), 16);
            Function f = fm.getFunctionContaining(toAddr(va));
            if (f == null) { println("no function at " + args[i]); continue; }
            seeds.add(f);
        }

        Set<Function> closure = closure(seeds, depth);
        println("closure size = " + closure.size());

        // candidate data address -> where it was referenced from
        Map<Long, List<String>> hits = new TreeMap<>();

        for (Function f : closure) {
            InstructionIterator it = currentProgram.getListing()
                    .getInstructions(f.getBody(), true);
            while (it.hasNext()) {
                Instruction ins = it.next();
                // Only 16-bit pointer immediates matter here. A Scalar from
                // "AND 0x7" or "CP 0x40" is a mask, not an address, and those
                // flood the output with false positives.
                if (!isPointerImmediate(ins)) continue;
                int n = ins.getNumOperands();
                for (int i = 0; i < n; i++) {
                    for (Object o : ins.getOpObjects(i)) {
                        if (!(o instanceof Scalar)) continue;
                        Scalar sc = (Scalar) o;
                        if (sc.bitLength() <= 8) continue;
                        long v = sc.getUnsignedValue();
                        if (v < minAddr || v >= maxAddr) continue;
                        Address a = toAddr(v);
                        if (!mem.contains(a)) continue;
                        if (inFunction(a)) continue;        // points at code
                        hits.computeIfAbsent(v, k -> new ArrayList<>())
                            .add(f.getName() + "@" + ins.getAddress()
                                 + " " + ins.toString());
                    }
                }
            }
        }

        PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(outFile), "UTF-8"));
        pw.println("# data addresses referenced by " + closure.size()
                   + " functions (depth " + depth + ")");
        for (Map.Entry<Long, List<String>> e : hits.entrySet()) {
            long va = e.getKey();
            // measure the run of bytes until the next known data address or code
            pw.printf("%n=== 0x%04x ===%n", va);
            int printed = 0;
            for (String s : e.getValue()) {
                if (printed++ > 6) { pw.println("    ..."); break; }
                pw.println("    from " + s);
            }
            Address a = toAddr(va);
            StringBuilder hex = new StringBuilder("    ");
            StringBuilder asc = new StringBuilder("    ");
            for (int k = 0; k < 48; k++) {
                Address b = a.add(k);
                if (!mem.contains(b)) break;
                int v;
                try { v = mem.getByte(b) & 0xff; } catch (Exception ex) { break; }
                hex.append(String.format("%02X ", v));
                asc.append(v >= 0x20 && v < 0x7f ? (char) v : '.');
                if (k % 16 == 15) {
                    pw.println(hex + " " + asc);
                    hex = new StringBuilder("    ");
                    asc = new StringBuilder("    ");
                }
            }
            if (hex.length() > 4) pw.println(hex + " " + asc);
        }
        pw.close();
        println("wrote " + outFile.getPath() + " with " + hits.size() + " data refs");
    }
}
