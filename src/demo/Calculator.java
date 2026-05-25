package demo;

/**
 * A simple Calculator class to demo the Java code editor autocompletion,
 * follow links, and indexing capabilities.
 */
public class Calculator {
    private int result = 0;

    public Calculator() {
        this.result = 0;
    }

    /**
     * Adds a value to the current result.
     */
    public void add(int value) {
        this.result += value;
    }

    /**
     * Subtracts a value from the current result.
     */
    public void subtract(int value) {
        this.result -= value;
    }

    /**
     * Returns the accumulated result.
     */
    public int getResult() {
        return this.result;
    }

    /**
     * Resets the calculator state.
     */
    public void clear() {
        this.result = 0;
    }
}
