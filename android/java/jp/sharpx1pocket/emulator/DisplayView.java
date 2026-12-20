package jp.sharpx1pocket.emulator;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Rect;
import android.view.View;

final class DisplayView extends View {
    static final int WIDTH = 640;
    private Bitmap bitmap;
    private final Rect destination = new Rect();
    private int[] pending;
    private int pendingHeight;
    private boolean pendingUpdate;

    DisplayView(Context context, MachineModel model) {
        super(context);
        pending = new int[WIDTH * model.maxHeight];
        setFocusableInTouchMode(true);
        // Keep input focus without painting Android's focus highlight over the game.
        setDefaultFocusHighlightEnabled(false);
        setContentDescription(model.label + " 画面");
    }

    synchronized int[] publish(int[] pixels, int height) {
        int[] reusable = pending;
        pending = pixels;
        pendingHeight = height;
        pendingUpdate = true;
        postInvalidateOnAnimation();
        return reusable;
    }

    @Override protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        int screenWidth = Math.min(width, height * 4 / 3);
        int screenHeight = screenWidth * 3 / 4;
        int left = (width - screenWidth) / 2;
        int top = (height - screenHeight) / 2;
        destination.set(left, top, left + screenWidth, top + screenHeight);
    }

    @Override protected void onDraw(Canvas canvas) {
        synchronized (this) {
            if (pendingUpdate) {
                if (bitmap == null || bitmap.getHeight() != pendingHeight) {
                    bitmap = Bitmap.createBitmap(WIDTH, pendingHeight, Bitmap.Config.ARGB_8888);
                }
                bitmap.setPixels(pending, 0, WIDTH, 0, 0, WIDTH, pendingHeight);
                pendingUpdate = false;
            }
        }
        canvas.drawColor(Color.BLACK);
        if (bitmap != null) canvas.drawBitmap(bitmap, null, destination, null);
    }
}
