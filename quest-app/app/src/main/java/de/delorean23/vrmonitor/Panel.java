package de.delorean23.vrmonitor;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.opengl.GLES30;
import android.opengl.GLUtils;

/** Zeichnet die kleine Statusanzeige in eine OpenGL-Textur (wird aus dem nativen Teil aufgerufen). */
public final class Panel {
    private Panel() {}

    public static void upload(int texture, int w, int h, String[] lines) {
        Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);

        p.setColor(Color.argb(235, 12, 14, 28));
        c.drawRoundRect(new RectF(0, 0, w, h), 36, 36, p);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(6);
        p.setColor(Color.rgb(255, 80, 190));
        c.drawRoundRect(new RectF(6, 6, w - 6, h - 6), 32, 32, p);
        p.setStyle(Paint.Style.FILL);

        float y = 78;
        for (int i = 0; i < lines.length; i++) {
            if (i == 0) {
                p.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
                p.setTextSize(58);
                p.setColor(Color.rgb(90, 235, 255));
                c.drawText(lines[i], 40, y, p);
                y += 30;
            } else {
                p.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.NORMAL));
                p.setTextSize(40);
                p.setColor(i == lines.length - 1 ? Color.rgb(190, 190, 215) : Color.WHITE);
                if (i == lines.length - 1) p.setTextSize(33);
                y += 62;
                c.drawText(lines[i], 40, y, p);
            }
        }

        // OpenGL erwartet die unterste Zeile zuerst
        Matrix m = new Matrix();
        m.preScale(1f, -1f);
        Bitmap flipped = Bitmap.createBitmap(bmp, 0, 0, w, h, m, false);
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texture);
        GLUtils.texSubImage2D(GLES30.GL_TEXTURE_2D, 0, 0, 0, flipped);
        flipped.recycle();
        bmp.recycle();
    }
}
