import QtQuick

// An area chart of the recent population.
Canvas {
    id: root

    property var values: []
    property color stroke: "#5eead4"

    onValuesChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d");
        ctx.reset();
        const n = values.length;
        if (n < 2)
            return;
        let max = 1;
        for (const v of values)
            max = Math.max(max, v);
        const step = width / (n - 1);
        const y = v => height - 4 - (v / max) * (height - 12);

        ctx.beginPath();
        ctx.moveTo(0, height);
        for (let i = 0; i < n; i++)
            ctx.lineTo(i * step, y(values[i]));
        ctx.lineTo(width, height);
        ctx.closePath();
        const fill = ctx.createLinearGradient(0, 0, 0, height);
        fill.addColorStop(0, Qt.rgba(stroke.r, stroke.g, stroke.b, 0.35));
        fill.addColorStop(1, Qt.rgba(stroke.r, stroke.g, stroke.b, 0.0));
        ctx.fillStyle = fill;
        ctx.fill();

        ctx.beginPath();
        for (let i = 0; i < n; i++)
            i === 0 ? ctx.moveTo(0, y(values[0])) : ctx.lineTo(i * step, y(values[i]));
        ctx.lineWidth = 2;
        ctx.strokeStyle = stroke;
        ctx.stroke();

        ctx.beginPath();
        ctx.arc(width - 1, y(values[n - 1]), 3.5, 0, 2 * Math.PI);
        ctx.fillStyle = stroke;
        ctx.fill();
    }
}
