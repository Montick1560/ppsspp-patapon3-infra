package org.ppsspp.ppsspp;

import android.os.ParcelFileDescriptor;
import android.util.Log;

import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.concurrent.atomic.AtomicBoolean;

import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * TLS for the game's wss:// infrastructure connection (runtime net/ws_posix.cpp, PSPRECOMP_WS_ANDROID). The NDK has no
 * TLS library, so Android's own does it: certificate checked against the phone's trust store and the host name
 * verified. The game talks plain bytes over one end of a socket pair; two threads copy them to and from the TLS socket.
 */
final class TlsBridge {
    private TlsBridge() {}

    /** Connects to host:port with TLS and starts the copy threads; owns `fd` from here on (closed on failure). */
    static boolean open(String host, int port, int fd, int timeoutMs) {
        ParcelFileDescriptor pfd = ParcelFileDescriptor.adoptFd(fd);
        SSLSocket tls = null;
        try {
            Socket raw = new Socket();
            raw.setTcpNoDelay(true);  // game frames, not bulk data
            raw.connect(new InetSocketAddress(host, port), timeoutMs);
            raw.setSoTimeout(timeoutMs);
            tls = (SSLSocket) ((SSLSocketFactory) SSLSocketFactory.getDefault()).createSocket(raw, host, port, true);
            SSLParameters p = tls.getSSLParameters();
            p.setEndpointIdentificationAlgorithm("HTTPS");  // the certificate must name `host`
            tls.setSSLParameters(p);
            tls.startHandshake();
            if (!HttpsURLConnection.getDefaultHostnameVerifier().verify(host, tls.getSession()))
                throw new IOException("certificate does not match " + host);
            tls.setSoTimeout(0);  // from here the game decides when the connection ends
        } catch (IOException | RuntimeException e) {
            Log.w("P3Tls", "TLS to " + host + ":" + port + " failed: " + e);
            close(tls, pfd);
            return false;
        }
        final SSLSocket s = tls;
        final AtomicBoolean done = new AtomicBoolean();
        try {
            pump("tls->game", s.getInputStream(), new FileOutputStream(pfd.getFileDescriptor()), s, pfd, done);
            pump("game->tls", new FileInputStream(pfd.getFileDescriptor()), s.getOutputStream(), s, pfd, done);
        } catch (IOException e) {
            close(s, pfd);
            return false;
        }
        return true;
    }

    private static void pump(String name, InputStream in, OutputStream out, SSLSocket s, ParcelFileDescriptor pfd,
                             AtomicBoolean done) {
        Thread t = new Thread(() -> {
            byte[] buf = new byte[16384];
            try {
                for (int n; (n = in.read(buf)) > 0; ) {
                    out.write(buf, 0, n);
                    out.flush();
                }
            } catch (IOException ignored) {
                // either side closed: end both
            } finally {
                if (done.compareAndSet(false, true)) close(s, pfd);
            }
        }, "P3Tls " + name);
        t.setDaemon(true);
        t.start();
    }

    private static void close(SSLSocket s, ParcelFileDescriptor pfd) {
        try { if (s != null) s.close(); } catch (IOException ignored) { /* closing */ }
        // shutdown first: a thread blocked reading the socket pair wakes up, and the game reads the end of the stream.
        try { android.system.Os.shutdown(pfd.getFileDescriptor(), android.system.OsConstants.SHUT_RDWR); }
        catch (android.system.ErrnoException ignored) { /* already closed */ }
        try { pfd.close(); } catch (IOException ignored) { /* closing */ }
    }
}
