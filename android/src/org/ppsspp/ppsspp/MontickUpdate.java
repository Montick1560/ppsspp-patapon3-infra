package org.ppsspp.ppsspp;

import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.util.Base64;
import android.widget.Toast;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.os.SystemClock;
import java.util.Locale;
import androidx.core.content.FileProvider;
import java.io.*;
import java.math.BigInteger;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.security.spec.RSAPublicKeySpec;
import java.util.concurrent.atomic.AtomicBoolean;
import javax.net.ssl.HttpsURLConnection;

final class MontickUpdate {
    private static final String CHANNEL = "https://descargas.montick.app/update/ppsspp/";
    private static final AtomicBoolean checked = new AtomicBoolean();
    private static final int LIMIT = 128 * 1024 * 1024;

    private static void get(String path, OutputStream output, int limit, Download progress) throws IOException {
        HttpsURLConnection connection = (HttpsURLConnection)new URL(CHANNEL + path).openConnection();
        connection.setInstanceFollowRedirects(false);
        connection.setUseCaches(false);
        connection.setConnectTimeout(6000);
        connection.setReadTimeout(limit == LIMIT ? 30000 : 6000);
        try {
            if (connection.getResponseCode() != 200) throw new IOException("Update unavailable");
            long total = connection.getContentLengthLong();
            if (total > limit) throw new IOException("Size limit");
            long received = 0, next = 0;
            try (InputStream input = connection.getInputStream()) {
                byte[] buffer = new byte[65536];
                int n;
                while ((n = input.read(buffer)) != -1) {
                    if ((limit -= n) < 0) throw new IOException("Size limit");
                    output.write(buffer, 0, n);
                    received += n;
                    if (progress != null) {
                        if (progress.cancelled.get()) throw new InterruptedIOException();
                        long now = SystemClock.elapsedRealtime();
                        if (now >= next || received == total) {
                            progress.report(received, total);
                            next = now + 100;
                        }
                    }
                }
            }
        } finally {
            connection.disconnect();
        }
    }

    static String[] verify(String text) throws GeneralSecurityException {
        String[] lines = text.trim().split("\\r?\\n");
        if (lines.length != 2 || !lines[0].matches("montick-ppsspp-v1\\|[1-9][0-9]{0,8}\\|[0-9a-f]{64}\\|[0-9a-f]{64}"))
            throw new SignatureException();
        BigInteger modulus = new BigInteger(1, Base64.decode(BuildConfig.MONTICK_MODULUS, Base64.DEFAULT));
        Signature signature = Signature.getInstance("SHA256withRSA");
        signature.initVerify(KeyFactory.getInstance("RSA").generatePublic(new RSAPublicKeySpec(modulus, BigInteger.valueOf(65537))));
        signature.update(lines[0].getBytes(StandardCharsets.US_ASCII));
        if (!signature.verify(Base64.decode(lines[1], Base64.DEFAULT))) throw new SignatureException();
        return lines[0].split("\\|");
    }

    static void check(PpssppActivity activity) {
        // The update channel only carries the arm64 package.
        if (!android.os.Process.is64Bit()) return;
        if (!checked.compareAndSet(false,true)) return;
        new Thread(() -> {
            try {
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                get("latest.txt?t=" + System.currentTimeMillis()/1000, out, 4096, null);
                String[] release = verify(out.toString("US-ASCII"));
                if (Integer.parseInt(release[1]) <= BuildConfig.MONTICK_REVISION) return;
                activity.runOnUiThread(() -> {
                    if (activity.isFinishing() || activity.isDestroyed() || !activity.hasWindowFocus()) {
                        checked.set(false);
                        return;
                    }
                    new AlertDialog.Builder(activity)
                        .setTitle("Montick Infra r" + release[1])
                        .setMessage("Hay una actualización disponible. Android te pedirá confirmar la instalación. Guarda tu partida antes de continuar.")
                        .setNegativeButton("Más tarde", null)
                        .setPositiveButton("Descargar", (dialog, which) -> new Download(activity, release).start())
                        .show();
                });
            } catch (Exception ignored) {
                // Missing channel or offline: keep the emulator usable.
            }
        }, "MontickCheck").start();
    }

    static String describe(long bytes, long total) {
        if (total <= 0) return String.format(Locale.getDefault(), "%.1f MB descargados", bytes / 1e6);
        return String.format(Locale.getDefault(), "%d%%    ·    %.1f de %.1f MB",
            Math.min(100, bytes * 100 / total), bytes / 1e6, total / 1e6);
    }

    private static final class Download {
        final PpssppActivity activity;
        final String[] release;
        final AtomicBoolean cancelled = new AtomicBoolean();
        final AlertDialog dialog;
        final ProgressBar bar;
        final TextView detail;

        Download(PpssppActivity activity, String[] release) {
            this.activity = activity;
            this.release = release;
            LinearLayout body = new LinearLayout(activity);
            body.setOrientation(LinearLayout.VERTICAL);
            int pad = Math.round(24 * activity.getResources().getDisplayMetrics().density);
            body.setPadding(pad, pad / 2, pad, pad / 2);
            detail = new TextView(activity);
            detail.setTextSize(16);
            detail.setText("Conectando con el servidor…");
            detail.setPadding(0, 0, 0, pad / 2);
            body.addView(detail);
            bar = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
            bar.setIndeterminate(true);
            bar.setMax(100);
            body.addView(bar, LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            dialog = new AlertDialog.Builder(activity)
                .setTitle("Descargando Montick Infra r" + release[1])
                .setView(body)
                .setNegativeButton("Cancelar", (d, which) -> cancelled.set(true))
                .setOnCancelListener(d -> cancelled.set(true))
                .create();
            dialog.setCanceledOnTouchOutside(false);
        }

        void start() {
            dialog.show();
            new Thread(this::download, "MontickDownload").start();
        }

        boolean visible() {
            return !cancelled.get() && !activity.isFinishing() && !activity.isDestroyed() && dialog.isShowing();
        }

        void report(long bytes, long total) {
            activity.runOnUiThread(() -> {
                if (!visible()) return;
                if (total > 0) {
                    bar.setIndeterminate(false);
                    bar.setProgress((int)Math.min(100, bytes * 100 / total), true);
                }
                detail.setText(describe(bytes, total));
            });
        }

        void download() {
            File apk = new File(activity.getCacheDir(), "montick-update-" + release[1] + ".apk");
            try {
                MessageDigest sha = MessageDigest.getInstance("SHA-256");
                try (OutputStream out = new DigestOutputStream(new FileOutputStream(apk), sha)) {
                    get(release[1]+"/android-arm64.apk", out, LIMIT, this);
                }
                if (cancelled.get()) throw new InterruptedIOException();
                activity.runOnUiThread(() -> {
                    if (visible()) {
                        dialog.setTitle("Verificando actualización");
                        detail.setText("Comprobando la descarga…");
                        bar.setIndeterminate(true);
                    }
                });
                if (!new BigInteger(1,sha.digest()).equals(new BigInteger(release[3],16))) throw new SignatureException();
                Uri uri = FileProvider.getUriForFile(activity, activity.getPackageName()+".fileprovider", apk);
                Intent install = new Intent(Intent.ACTION_VIEW).setDataAndType(uri,"application/vnd.android.package-archive")
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                activity.runOnUiThread(() -> {
                    if (!visible()) {
                        apk.delete();
                        return;
                    }
                    dialog.dismiss();
                    new AlertDialog.Builder(activity)
                        .setTitle("Montick Infra r" + release[1] + " listo")
                        .setMessage("Descarga verificada. Guarda tu partida antes de continuar. Android te pedirá confirmar la instalación.")
                        .setNegativeButton("Más tarde", (d, which) -> apk.delete())
                        .setOnCancelListener(d -> apk.delete())
                        .setPositiveButton("Instalar", (d, which) -> {
                            try { activity.startActivity(install); }
                            catch (RuntimeException ex) { failed(activity); }
                        }).show();
                });
            } catch (Exception ex) {
                apk.delete();
                activity.runOnUiThread(() -> {
                    if (!visible()) return;
                    dialog.dismiss();
                    new AlertDialog.Builder(activity)
                        .setTitle("No se pudo actualizar")
                        .setMessage(ex instanceof SignatureException ? "La descarga no superó la verificación." :
                            "Revisa tu conexión y el espacio disponible.")
                        .setNegativeButton("Cerrar", null)
                        .setPositiveButton("Reintentar", (d, which) -> new Download(activity, release).start())
                        .show();
                });
            }
        }
    }

    private static void failed(PpssppActivity activity) {
        Toast.makeText(activity, "No se pudo actualizar Montick Infra. Vuelve a intentarlo al reiniciar.", Toast.LENGTH_LONG).show();
    }
}
