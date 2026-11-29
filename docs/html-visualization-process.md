# Process for HTML math and visualization documents

Use this process for standalone, diagram-heavy explanatory HTML such as
`board_coords.html`. The goal is to spend effort on the explanation and geometry,
not on repeatedly inventing CSS, hand-placing SVG points, or visually guessing
whether colors work.

## 1. Separate four concerns

Keep these decisions distinct:

| Concern | Question | Typical artifact |
| --- | --- | --- |
| Content | What should a reader understand? | Outline, prose, worked examples |
| Geometry | Are the math and diagram coordinates correct? | Formulas and a small generator or audit script |
| Presentation | Is the page readable and consistent? | One reused theme and semantic classes |
| Validation | Can another reader or tool find a mistake? | Automated checks, screenshots, independent review |

A strange-looking number in the presentation does not automatically imply a bad
mathematical model. Likewise, a correct formula does not excuse a distorted
illustration of that formula.

## 2. Start with the reader and the queries

Before writing markup:

1. State the intended reader's knowledge. For example: “total stranger, basic
   arithmetic and coordinates, no programming knowledge.”
2. List the questions the document must answer. For a board these may include
   membership, neighbors, distances, legal constructions, drawing positions, and
   nearest-point selection.
3. Read the relevant specification or implementation, but do not automatically
   copy its API, data structures, member names, or control flow into a math guide.
4. Introduce notation immediately before it is used. Explain symbols such as
   absolute value, `max`, coordinate addition, and “continuous value” in words.
5. Prefer a progression from a small complete example to the general rule, then
   to edge cases and optional advanced shortcuts.

Organize the page around **reader questions**, not around source files or
implementation components.

## 3. Do not design raw CSS for every document

### Reuse a checked skeleton

For one new document, start from the closest approved document and retain its
layout, typography, spacing, formulas, figures, tables, responsive rules, and
semantic SVG classes. Replace content rather than reinventing presentation.

For multiple related documents, extract the shared theme and figure primitives
into one maintained asset or template. Do this when the second document creates
a real need; do not prematurely build a framework for one page.

For a large documentation set, prefer an existing documentation generator or
component system already used by the project. Ask before adding dependencies.

### Use semantic roles, not one-off colors

Content and generated SVG should request roles such as:

- page, panel, formula, figure, primary text, secondary text;
- grid, outline, object, selected object, target;
- axis or series names;
- success, warning, and note.

Keep the mapping from those roles to actual colors in the shared theme. Avoid
placing new color literals in individual shapes. A diagram generator should emit
`class="target"`, not choose a new pink for that particular target.

Never rely on color alone to communicate identity or state. Include a label,
shape, line style, or legend entry as well.

### Prefer exact, self-contained rendering

A standalone file should work offline. Avoid remote fonts, scripts, images, and
styles unless the document explicitly requires them. Use ordinary system fonts
and native HTML/SVG where practical. Add interactivity only when it improves the
explanation.

## 4. Generate geometry instead of hand-drawing it

SVG is an output format, not the preferred place to invent geometry.

1. Define the mathematical model and a small set of inputs.
2. Generate peg positions, paths, polygons, arrows, and labels from the same
   projection used by the prose.
3. Give generated elements semantic classes and accessible names.
4. Assert mathematical invariants before accepting the SVG.
5. Hand-tune only layout concerns such as label offsets and margins, and inspect
   those adjustments in a browser.

For the axial board example, one canonical projection is enough:

```text
scale_x = drawing_units_per_board_unit * spacing
screen_x = origin_x + scale_x * (q + r / 2)
screen_y = origin_y + scale_x * (sqrt(3) / 2) * r
```

Use a temporary generator or audit script when that is simpler than creating a
permanent one. Generated geometry is still validated geometry even if the final
HTML contains static SVG.

### Assertions worth making

Adapt these to the figure:

- all supposedly equal edges have equal length within pixel-rounding tolerance;
- all highlighted vertices are the vertices named in the caption;
- a right-angle marker is at an actual perpendicular intersection;
- a triangle polygon reaches all three declared vertices;
- every band has four points and three steps;
- a displayed target agrees with its worked numerical example;
- every referenced anchor and ARIA ID exists and is unique;
- all coordinates stay inside the intended view box, including labels and arrows.

Do not hide a geometry error by loosening the test. Tight tolerances are for
exact calculations; a small explicit tolerance is for rounded pixel coordinates.

## 5. Automate color and contrast checks

Do not select colors by repeatedly looking at screenshots and guessing.

1. Choose a palette once at the theme level.
2. Compute relative luminance and contrast in a validation script.
3. Test text against its **composited** background when fills use opacity.
4. Use at least 4.5:1 for normal text and 3:1 for large text. Aim for 3:1 for
   meaningful graphical boundaries and controls. Purely decorative grid lines
   may be quieter if no information depends on seeing them.
5. Check every semantic combination: ordinary text, muted text, links, formula
   surfaces, notes, labels over colored regions, selected objects, and targets.
6. Check both desktop and mobile screenshots after automated contrast passes;
   contrast does not detect tiny labels, overlap, clipping, or unclear hierarchy.

A translucent yellow triangle can make a previously acceptable gray label fail.
The contrast calculation must therefore combine the fill, its opacity, and the
figure background rather than comparing against the page background.

## 6. Validate in layers

### Markup and accessibility

Automate what is practical:

- HTML parses without unexpected errors;
- every inline SVG is XML-well-formed;
- IDs are unique;
- fragment links and `aria-labelledby` references resolve;
- every visual figure has a useful title, description, or equivalent text;
- no implementation-only vocabulary remains when the requirement is math-only.

A standard-library HTML parser plus an XML parser is useful, but it is not a full
HTML standards validator. Report only what the chosen tool actually checks.

### Mathematics

Independently enumerate small cases instead of trusting examples alone. Useful
checks include totals, boundary cases, reversed inputs, ties, outside points, and
examples selected specifically to disprove a shortcut.

Verify a suspected discrepancy before announcing it. If it belongs to another
specification, report it separately rather than silently editing beyond scope.

### Browser rendering

Inspect real browser output after every substantive visual change:

- desktop and narrow mobile widths;
- all figures, not just the first viewport;
- expanded and collapsed interactive content;
- long formulas and tables for page-level overflow;
- text clipping, label collisions, arrow endpoints, and figure proportions.

Prefer browser automation already available in the environment, especially for
full-page screenshots, element crops, and scrolling. Do not install a browser or
framework just for convenience without approval.

### Firefox command-line lessons

When only Firefox CLI screenshots are available:

- Run headless Firefox with an isolated temporary profile; do not close or alter
  the user's existing browser process.
- Create the requested profile directory first if Firefox requires it to exist.
- Keep profiles and screenshots in the approved temporary area.
- Check tool output and verify that a fresh image was produced. A browser command
  can print a profile error yet return an apparently successful status.
- Firefox CLI may ignore URL fragments and capture the page top. For section
  screenshots, generate a temporary section-only copy or take a tall screenshot
  and crop it locally with an available image tool.

Read the resulting images after capture. A successful screenshot command is not
a visual review.

## 7. Use bounded independent review rounds

Independent readers are most effective after automated geometry and markup
checks have removed obvious defects.

1. Give the reviewer the audience, document goal, and exclusions.
2. Ask for mathematical errors, visual/text disagreement, missing prerequisites,
   unclear progression, and scope violations.
3. Separate required corrections from optional polish.
4. Keep the file stable while a reviewer is reading it.
5. Apply required corrections, then use a fresh reviewer when an independent
   reading matters.
6. Set a maximum round count, such as 10, but stop when a reviewer finds no
   substantive issues. Do not manufacture suggestions to consume every round.
7. Apply minor approved polish without reopening the substantive review, then
   rerun the affected automated and visual checks.

### Reusable reviewer prompt

Replace the bracketed fields before sending this complete prompt:

```text
Act as a total stranger to this project with [READER KNOWLEDGE].
Read [DOCUMENT PATH] in full. Do not edit files.

The document's goal is [GOAL]. Its standards are [EXPLANATION AND VISUAL STANDARDS].
The final document must [SCOPE REQUIREMENTS AND EXCLUSIONS].

Check every section for mathematical or numerical errors, misleading diagrams,
undefined notation, missing prerequisites, unclear progression, text/figure
disagreement, accessibility problems, and mobile or desktop layout risks visible
from the source. Independently recompute important examples and counts rather
than trusting them.

Distinguish substantive required fixes from optional polish. Give exact reasons
and concrete corrections. If no substantive issue remains, explicitly say that
the review loop can stop.
```

## 8. Keep changes and artifacts controlled

- Inspect the working tree first so pre-existing user changes are not mistaken
  for task output or overwritten.
- Keep one change intention per edit batch: mathematical correction,
  accessibility correction, and presentation redesign should be distinguishable.
- Leave unrelated specifications and source files untouched.
- Put browser profiles, generated HTML excerpts, scripts, and screenshots in the
  approved temporary directory, not beside the document.
- Do not run global installs or mutate repository history for document work.
- In the final report, list what changed, what was independently checked, the
  review round count, and any unresolved discrepancy or limitation.

## 9. Reusable lessons from `board_coords.html`

| Lesson | Reusable rule |
| --- | --- |
| `0.7` and `0.35` looked unrelated | Parameterize with `d` and `d/2`; distinguish model coordinates from drawing scale. |
| Four pegs were once called a four-step walk | Count points and intervals separately: four points require three steps and have length `3d`. |
| Three side directions were confused with two triangle orientations | Keep axis families and visual orientations as separate concepts. |
| An outside construction anchor appeared invalid | Test the actual output vertices, not an auxiliary parameter that need not belong to the result. |
| Independent axial rounding produced a lattice point but not always the nearest one | Test the property being claimed; validity and optimality are different. |
| Two selected pegs did not always select one band | Check whether a query is unique before presenting it as a single answer. |
| A right-angle marker sat at a 60° apex | Validate marker geometry as well as vertex geometry. |
| A label passed against one background and failed over a translucent fill | Calculate contrast against the composited background. |
| Fragment URLs did not produce section screenshots | Verify the testing tool's behavior instead of assuming a successful image is the requested view. |

## 10. Definition of done

A document is ready when:

- its main questions are answered in a beginner-appropriate order;
- prose, formulas, captions, and geometry agree;
- small cases and counterexamples have been recomputed;
- the page uses a reused centralized theme rather than a new ad hoc palette;
- automated markup, contrast, and relevant geometry checks pass;
- desktop and mobile images have actually been inspected;
- all required independent-review findings are resolved and the stopping
  criterion has been reached;
- unrelated files and pre-existing changes remain untouched.
