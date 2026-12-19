function layout() {
    return {
        name: "Dual 50/50",
        getFrameAssignments: (windows, screenFrame) => {
            const halfW = Math.floor(screenFrame.width / 2);
            return windows.reduce((frames, window, index) => {
                if (index === 0) {
                    // Single window always occupies Left 50% (never stretches full 5120px width).
                    frames[window.id] = {
                        x: screenFrame.x,
                        y: screenFrame.y,
                        width: halfW,
                        height: screenFrame.height
                    };
                } else {
                    // Secondary windows share Right 50% evenly.
                    const rightCount = windows.length - 1;
                    const slotH = Math.floor(screenFrame.height / rightCount);
                    const rIdx = index - 1;
                    frames[window.id] = {
                        x: screenFrame.x + halfW,
                        y: screenFrame.y + rIdx * slotH,
                        width: screenFrame.width - halfW,
                        height: rIdx === rightCount - 1
                            ? (screenFrame.height - rIdx * slotH)
                            : slotH
                    };
                }
                return frames;
            }, {});
        }
    };
}
