// Seed an MSX cartridge for Ghidra: header entries + the BASIC extension token
// table, then let auto-analysis expand from those roots.
//
// Designed to run as -preScript (before analysis), so the analyzers get real
// entry points to work from instead of the 0-function result a headerless raw
// binary produces.
//
// Why the token table matters: the cart header only names INIT/STATEMENT/
// DEVICE. Everything the user can actually invoke (CALL SAY, CALL PLAY, ...)
// sits behind the token table that STATEMENT walks, and nothing in the header
// points at it. Parsing it here turns one root into ~40.
//
// Usage: SeedCart.java [hexAddr ...]
//   Extra addresses are seeded as functions as well.
//@category MSX

import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.SourceType;

public class SeedCart extends GhidraScript {

    private Memory mem;

    private long readLe16(Address a) throws Exception {
        int lo = mem.getByte(a) & 0xff;
        int hi = mem.getByte(a.add(1)) & 0xff;
        return (hi << 8) | lo;
    }

    private String seed(long va, String name) {
        if (va == 0) return "SKIP " + name + " (null)";
        Address a = toAddr(va);
        if (!mem.contains(a)) return "SKIP " + name + " @" + Long.toHexString(va) + " (unmapped)";
        try {
            disassemble(a);
        } catch (Exception e) {
            return "DISASM-FAIL " + name + " @" + Long.toHexString(va) + " " + e.getMessage();
        }
        Function f = getFunctionAt(a);
        if (f == null) {
            try {
                new CreateFunctionCmd(a).applyTo(currentProgram, monitor);
                f = getFunctionAt(a);
            } catch (Exception e) {
                // fall through, address is still disassembled
            }
        }
        if (f != null) {
            try {
                f.setName(name, SourceType.USER_DEFINED);
            } catch (Exception e) {
                // duplicate name is harmless
            }
        }
        return "SEED " + name + " @" + Long.toHexString(va) + (f != null ? "" : " (no function)");
    }

    /**
     * The token table is a run of records: <printable name> 00 <addr16 LE>.
     * There is no length or count field, so try every offset as a candidate
     * start and keep the longest run whose targets land inside the image.
     * (The first record is not preceded by a NUL, so "starts after a NUL" is
     * not a usable filter here.)
     */
    private long findTokenTable(long min, long max) throws Exception {
        long best = -1;
        int bestLen = 0;
        for (long o = min; o < max - 64; o++) {
            int b = mem.getByte(toAddr(o)) & 0xff;
            if (b < 0x30 || b > 0x5a) continue;          // BASIC tokens are upper-case

            long cur = o;
            int ok = 0;
            for (int i = 0; i < 64; i++) {
                Address na = toAddr(cur);
                if (!mem.contains(na)) break;
                int c = mem.getByte(na) & 0xff;
                int len = 0;
                while (c >= 0x21 && c <= 0x7a && len < 12) {
                    len++;
                    cur++;
                    if (!mem.contains(toAddr(cur))) break;
                    c = mem.getByte(toAddr(cur)) & 0xff;
                }
                if (len < 2 || c != 0) break;
                long tgt = readLe16(toAddr(cur + 1));
                if (tgt < min || tgt >= max) break;
                cur += 3;
                ok++;
            }
            if (ok > bestLen) { bestLen = ok; best = o; }
        }
        return bestLen >= 8 ? best : -1;
    }

    @Override
    public void run() throws Exception {
        mem = currentProgram.getMemory();
        long base = currentProgram.getMinAddress().getOffset();
        long end = currentProgram.getMaxAddress().getOffset() + 1;
        println("cart base = 0x" + Long.toHexString(base) + "  end = 0x" + Long.toHexString(end));

        long init = 0, stmt = 0, dev = 0;
        int id0 = mem.getByte(toAddr(base)) & 0xff;
        int id1 = mem.getByte(toAddr(base + 1)) & 0xff;
        if (id0 == 0x41 && id1 == 0x42) {
            init = readLe16(toAddr(base + 2));
            stmt = readLe16(toAddr(base + 4));
            dev  = readLe16(toAddr(base + 6));
            println("header: INIT=0x" + Long.toHexString(init)
                    + " STATEMENT=0x" + Long.toHexString(stmt)
                    + " DEVICE=0x" + Long.toHexString(dev));
            println(seed(init, "cart_INIT"));
            println(seed(stmt, "cart_STATEMENT"));
            println(seed(dev,  "cart_DEVICE"));
        } else {
            println("no 'AB' header (id bytes "
                    + Integer.toHexString(id0) + " " + Integer.toHexString(id1) + ")");
        }

        long tbl = findTokenTable(base, end);
        if (tbl < 0) {
            println("token table: NOT FOUND");
        } else {
            println("token table @ 0x" + Long.toHexString(tbl));
            long cur = tbl;
            int n = 0;
            while (mem.contains(toAddr(cur))) {
                int c = mem.getByte(toAddr(cur)) & 0xff;
                if (c == 0) break;
                StringBuilder sb = new StringBuilder();
                while (c >= 0x21 && c <= 0x7a) {
                    sb.append((char) c);
                    cur++;
                    c = mem.getByte(toAddr(cur)) & 0xff;
                }
                if (sb.length() == 0 || c != 0) break;
                long tgt = readLe16(toAddr(cur + 1));
                cur += 3;
                if (tgt < base || tgt >= end) break;
                println("  " + String.format("%-6s", sb) + " -> " + seed(tgt, "tok_" + sb));
                n++;
            }
            println("token entries seeded: " + n);
        }

        for (String s : getScriptArgs()) {
            long va = Long.parseLong(s.replace("0x", ""), 16);
            println(seed(va, "sub_" + Long.toHexString(va)));
        }
    }
}
