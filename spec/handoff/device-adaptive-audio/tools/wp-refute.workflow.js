export const meta = {
  name: 'sonus-dax-wp-refute',
  description: 'Adversarial review of one pushed Sonus work package: lens reviewers find defects, one skeptic per finding tries to refute it',
  phases: [
    { title: 'Review', detail: 'one reviewer per lens reads the diff and runs its own experiments' },
    { title: 'Verify', detail: 'one skeptic per finding, default refuted' },
  ],
}

const A = args
const COMMON = `You are part of an adversarial review of work package ${A.wp} ("${A.title}") of the Sonus task "device-adaptive audio".
Sonus is a C++20 game sound runtime. The code under review is a FIXED git worktree at ${A.worktree} (commit ${A.head}; the package's changes are \`git diff ${A.base} ${A.head}\`${A.paths ? ` -- ${A.paths}` : ''}).
Design documents inside that worktree: common design ${A.worktree}/spec/handoff/device-adaptive-audio/FINAL.md, this package's brief ${A.worktree}/${A.brief}.
House rules: ${A.worktree}/README.md, ${A.worktree}/spec/architecture/design.md, ${A.worktree}/spec/interface/CONTRACTS.md.

Hard rules for you:
- The worktree is READ-ONLY for you: do not edit, create or delete files in it, do not run git commands that change it, do not run cmake/ninja in its existing build directories other than executing already built binaries. ${A.builds}
- Put every file you write (harnesses, scripts, notes) under your own scratch directory ${A.scratch}/<your-label>/ (create it). Compile small standalone programs there against the prebuilt libraries if you want to run code.
- Do not touch any other directory under /home/user, do not push, do not message other sessions.
- Evidence beats opinion: a finding needs a path:line and, where it is about behaviour, something you RAN (command and output) or a derivation a reader can check. Mark anything you did not run as "not run".
- The implementer already has tests; a finding is a real defect or gap against FINAL.md / the brief / the house rules, not a style preference. Do not report something the brief explicitly decided unless it makes the code wrong.`

const FINDINGS = {
  type: 'object',
  properties: {
    findings: {
      type: 'array',
      items: {
        type: 'object',
        properties: {
          title: { type: 'string' },
          severity: { type: 'string', enum: ['blocker', 'major', 'minor'] },
          file: { type: 'string' },
          line: { type: 'integer' },
          claim: { type: 'string', description: 'what is wrong, concretely' },
          evidence: { type: 'string', description: 'path:line quotes, commands run and their output, or the derivation' },
          reproduction: { type: 'string', description: 'exact steps or the path of the harness under the scratch directory; "none" if by reading' },
          suggestedFix: { type: 'string' },
        },
        required: ['title', 'severity', 'file', 'claim', 'evidence', 'reproduction', 'suggestedFix'],
      },
    },
    checkedAndFine: { type: 'string', description: 'what you checked and found correct, briefly, with how you checked it' },
    notChecked: { type: 'string', description: 'what you could not check and why' },
  },
  required: ['findings', 'checkedAndFine', 'notChecked'],
}

const VERDICT = {
  type: 'object',
  properties: {
    verdict: { type: 'string', enum: ['confirmed', 'partially-confirmed', 'refuted'] },
    correctedClaim: { type: 'string' },
    evidence: { type: 'string' },
    severity: { type: 'string', enum: ['blocker', 'major', 'minor', 'none'] },
    fixAdvice: { type: 'string' },
  },
  required: ['verdict', 'correctedClaim', 'evidence', 'severity', 'fixAdvice'],
}

const reviewPrompt = (lens) => `${COMMON}

Your label: review-${lens.key}. Your lens: **${lens.name}**.
${lens.focus}

Method: read FINAL.md (the parts named in the brief) and the brief first, then the diff, then attack. Spend most of your effort on running things and on derivations, not on reading alone. Return at most 8 findings, the most severe first; if you have more, say how many you dropped in notChecked. An empty findings list is a valid result if you really found nothing — say what you checked.`

const verifyPrompt = (f, lens) => `${COMMON}

Your label: verify-${lens.key}. A reviewer (lens "${lens.name}") reported the finding below. Your job is to REFUTE it: check every statement against the code in the worktree and re-run or re-derive the evidence yourself (the reviewer's harness, if any, is under ${A.scratch}/review-${lens.key}/ — read it critically, it may itself be wrong). Default to "refuted" if the evidence does not hold or you cannot reproduce it; "partially-confirmed" if a narrower claim holds (write that claim); "confirmed" only if you reproduced or re-derived it. Also judge the severity yourself and say what the smallest correct fix is.

Finding:
- title: ${f.title}
- severity (reviewer): ${f.severity}
- file: ${f.file}${f.line ? ':' + f.line : ''}
- claim: ${f.claim}
- evidence: ${f.evidence}
- reproduction: ${f.reproduction}
- suggested fix: ${f.suggestedFix}`

const results = await pipeline(
  A.lenses,
  (lens) => agent(reviewPrompt(lens), { label: `review:${lens.key}`, phase: 'Review', schema: FINDINGS }),
  (rev, lens) => {
    if (!rev) return { lens: lens.key, failed: true, findings: [] }
    return parallel((rev.findings || []).map((f, i) => () =>
      agent(verifyPrompt(f, lens), { label: `verify:${lens.key}:${i + 1}`, phase: 'Verify', schema: VERDICT })
        .then((v) => ({ ...f, verdict: v })),
    )).then((vs) => ({ lens: lens.key, checkedAndFine: rev.checkedAndFine, notChecked: rev.notChecked, findings: vs.filter(Boolean), unverified: (rev.findings || []).length - vs.filter(Boolean).length }))
  },
)
const out = results.filter(Boolean)
log(`${A.wp}: ${out.reduce((n, r) => n + r.findings.length, 0)} findings verified across ${out.length} lenses`)
return { wp: A.wp, head: A.head, lenses: out }
