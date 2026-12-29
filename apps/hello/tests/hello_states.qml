import VerifyLayout
import hello

// The states of hello's window whose layout is proved, besides the one it opens in.
LayoutStates {
    function milestone() {
        for (let i = 0; i < 10; i++)
            Hello.click();
    }

    // The most clicks that an int counts.
    function most() {
        milestone();
        replace("Clicked 10 times", "Clicked 2147483647 times");
        replace("10 clicks!", "2147483640 clicks!");
    }
}
