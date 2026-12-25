# Diagrams in a document

```mermaid
graph TD;
    Seed-->Root;
    Seed-->Stem;
    Root-->Tree;
    Stem-->Tree;
```

- in a list

  ```plantuml
  Rain -> Tree : water
  Tree --> Rain : clouds
  ```

This kind is not supported and stays code:

```mermaid
pie title Trees
  "Oak" : 12
```
