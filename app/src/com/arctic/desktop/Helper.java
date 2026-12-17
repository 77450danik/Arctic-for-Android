package com.arctic.desktop;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/** Client of {@link ShellHelper}. Blocking: call off the main thread. */
final class Helper {
    private Helper() {}

    /** Sends one command; returns the reply (empty if none) or null when the helper is not running. */
    static String call(String cmd) {
        try (Socket s = new Socket()) {
            s.connect(new InetSocketAddress("127.0.0.1", ShellHelper.PORT), 300);
            s.setSoTimeout(1500);
            s.getOutputStream().write((cmd + "\n").getBytes(StandardCharsets.UTF_8));
            s.getOutputStream().flush();
            s.shutdownOutput();
            StringBuilder sb = new StringBuilder();
            BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.UTF_8));
            for (String line; (line = r.readLine()) != null; ) sb.append(line).append('\n');
            return sb.toString();
        } catch (Exception e) {
            return null;
        }
    }
}
