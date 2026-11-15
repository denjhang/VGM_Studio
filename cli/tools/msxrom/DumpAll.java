// Decompile every function in the program into one .c per function, plus an
// index sorted by address and a call-graph edge list.
//
// Why not just DecompAt with a long address list: after SeedCart + analysis the
// program has 150+ functions whose addresses we don't know up front, and the
// interesting ones (the depth behind CALL SAY) are only reachable through the
// graph.
//
// Usage: DumpAll.java <outDir> [minAddrHex]
//   minAddrHex restricts output to functions at or above that address.
//@category MSX

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import java.io.*;
import java.util.*;

public class DumpAll extends GhidraScript {

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            println("usage: DumpAll <outDir> [minAddrHex]");
            return;
        }
        File outDir = new File(args[0]);
        outDir.mkdirs();
        long minAddr = args.length > 1
                ? Long.parseLong(args[1].replace("0x", ""), 16) : 0;

        DecompInterface ifc = new DecompInterface();
        DecompileOptions opts = new DecompileOptions();
        opts.setMaxPayloadMBytes(256);
        ifc.setOptions(opts);
        ifc.toggleCCode(true);
        ifc.toggleSyntaxTree(false);
        ifc.setSimplificationStyle("decompile");
        if (!ifc.openProgram(currentProgram)) {
            println("decompiler failed to open program");
            return;
        }

        FunctionManager fm = currentProgram.getFunctionManager();
        List<Function> fns = new ArrayList<>();
        for (Function f : fm.getFunctions(true)) fns.add(f);
        println("decompiling " + fns.size() + " functions into " + outDir.getPath());

        StringBuilder idx = new StringBuilder();
        StringBuilder edges = new StringBuilder();
        int done = 0, failed = 0;

        for (Function f : fns) {
            long addr = f.getEntryPoint().getOffset();
            if (addr < minAddr) continue;

            DecompileResults res = ifc.decompileFunction(f, 120, monitor);
            String c = res.getDecompiledFunction() != null
                    ? res.getDecompiledFunction().getC()
                    : "// DECOMPILE FAILED: " + res.getErrorMessage();
            if (res.getDecompiledFunction() == null) failed++;

            String name = sanitize(f.getName());
            File out = new File(outDir, String.format("%06x_%s.c", addr, name));
            PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                    new FileOutputStream(out), "UTF-8"));
            pw.println("// " + currentProgram.getName()
                    + "  entry=" + Long.toHexString(addr)
                    + "  ghidraName=" + f.getName());
            pw.println("// body=" + f.getBody().getMinAddress()
                    + " .. " + f.getBody().getMaxAddress());
            pw.println();
            pw.println("// ---- callers ----");
            for (Function c2 : f.getCallingFunctions(monitor)) {
                pw.println("//   " + c2.getName() + " @ " + c2.getEntryPoint());
                edges.append(f.getName()).append(" <- ")
                     .append(c2.getName()).append("\n");
            }
            pw.println("// ---- callees ----");
            for (Function c2 : f.getCalledFunctions(monitor)) {
                pw.println("//   " + c2.getName() + " @ " + c2.getEntryPoint());
            }
            pw.println();
            pw.println(c);
            pw.close();

            idx.append(String.format("%06x  %-32s %s%n", addr, f.getName(),
                    res.getDecompiledFunction() == null ? "FAILED" : ""));
            done++;
        }

        PrintWriter iw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(new File(outDir, "_index.txt")), "UTF-8"));
        iw.print(idx);
        iw.close();

        PrintWriter ew = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(new File(outDir, "_edges.txt")), "UTF-8"));
        ew.print(edges);
        ew.close();

        println("wrote " + done + " functions, " + failed + " failed");
    }

    private String sanitize(String s) {
        return s.replaceAll("[^A-Za-z0-9_.]", "_");
    }
}
