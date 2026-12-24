package demo;

/** Greets people. */
@FunctionalInterface
public interface Greeter {
    int MAX_NAMES = 10;
    String greet(String name);

    static void main(String[] args) {
        Greeter greeter = name -> """
            Hello, "%s"
            """.formatted(name);
        System.out.println(greeter.greet("you") + 'c' + null); // done
    }
}
