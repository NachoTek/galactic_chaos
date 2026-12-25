import { createHmac, timingSafeEqual } from "node:crypto";
import { readFile } from "node:fs/promises";
import { homedir } from "node:os";
import { join } from "node:path";

const { workflow, webhook, WebhookRequest, step, title } = T3;
const configDir = join(homedir(), ".t3", "forgejo-ci-dry-run");
const homeRepo = join(homedir(), "repos", "home-repo");
const terminalStatuses = ["success", "failure", "cancelled", "skipped"];

function result(decision: string, reason: string, signature: string, prompt = "") {
  return { decision, reason, signature, prompt };
}

async function inspectDelivery(request: { method: string; headers: Record<string, string>; body: string }) {
  const signature = request.headers["x-forgejo-signature"] ?? "";
  if (request.method !== "POST" || !/^[0-9a-f]{64}$/i.test(signature)) {
    return result("rejected", "Expected a signed Forgejo POST.", "invalid");
  }
  const secret = (await readFile(join(configDir, "secret"), "utf8")).trim();
  if (!secret) return result("blocked", "Webhook secret is empty.", "unchecked");
  const expected = createHmac("sha256", secret).update(request.body, "utf8").digest();
  if (!timingSafeEqual(expected, Buffer.from(signature, "hex"))) {
    return result("rejected", "Forgejo signature verification failed.", "invalid");
  }
  const skip = (reason: string) => result("ineligible", reason, "verified");
  const blocked = (reason: string) => result("blocked", reason, "verified");

  const eventName = request.headers["x-forgejo-event"] ?? "";
  if (eventName !== "workflow_run" && !terminalStatuses.some((status) => eventName === `workflow_run_${status}`)) {
    return skip("Expected a terminal workflow_run event.");
  }

  let event, source;
  try {
    event = JSON.parse(request.body);
    source = JSON.parse(event.run?.event_payload ?? "{}");
  } catch {
    return skip("Malformed Forgejo workflow or PR payload.");
  }
  const run = event.run;
  if (event.action !== "run_completed" || !terminalStatuses.includes(run?.status)) {
    return skip("Workflow run has not reached a supported terminal state.");
  }
  if (run.trigger_event !== "pull_request" || run.is_fork_pull_request !== false) {
    return skip("Workflow was not triggered by a same-repository PR.");
  }

  const repository = run.repository?.full_name;
  const prNumber = source?.number ?? source?.pull_request?.number;
  const eventHead = source?.pull_request?.head?.sha;
  if (typeof repository !== "string" || !/^[\w.-]+\/[\w.-]+$/.test(repository) ||
      !Number.isSafeInteger(prNumber) || prNumber < 1 ||
      !Number.isSafeInteger(run.id) || run.id < 1 ||
      typeof eventHead !== "string" || !/^[0-9a-f]{40}$/i.test(eventHead)) {
    return skip("Workflow could not be tied to a repository, PR and head commit.");
  }

  const config = JSON.parse(await readFile(join(configDir, "config.json"), "utf8"));
  const route = Object.hasOwn(config.repositories, repository) ? config.repositories[repository] : undefined;
  if (!route?.workflows.includes(run.workflow_id)) return skip("Repository or workflow is not enrolled.");
  if (!route.pullRequests.includes(prNumber)) return skip("PR is not enrolled as internal.");

  const origin = new URL(config.origin);
  if (origin.protocol !== "https:" &&
      !(origin.protocol === "http:" && origin.hostname === "127.0.0.1")) {
    return blocked("Forgejo origin must use HTTPS or loopback HTTP for a test fixture.");
  }
  const token = (await readFile(join(configDir, "api-token"), "utf8").catch((error) => {
    if (error.code !== "ENOENT") throw error;
    return "";
  })).trim();
  const headers: Record<string, string> = { Accept: "application/json" };
  if (token) headers.Authorization = `token ${token}`;
  const repoPath = repository.split("/").map(encodeURIComponent).join("/");
  let pr;
  try {
    const response = await fetch(new URL(`/api/v1/repos/${repoPath}/pulls/${prNumber}`, origin), {
      headers, redirect: "error", signal: AbortSignal.timeout(10_000),
    });
    if (!response.ok) return blocked(`Forgejo PR lookup returned HTTP ${response.status}.`);
    pr = await response.json();
  } catch {
    return blocked("Forgejo PR lookup failed.");
  }
  if (pr.state !== "open" || pr.base?.ref !== "main" || pr.base?.repo?.full_name !== repository ||
      pr.head?.repo?.full_name !== repository) {
    return skip("PR is closed, targets a different base, or comes from an external repository.");
  }
  if (pr.head?.sha !== eventHead) return skip("CI completed for a superseded PR head.");

  const prUrl = new URL(`/${repoPath}/pulls/${prNumber}`, origin).href;
  const runUrl = new URL(`/${repoPath}/actions/runs/${Number.isSafeInteger(run.index_in_repo) && run.index_in_repo > 0 ? run.index_in_repo : run.id}`, origin).href;
  const nextAction = run.status === "failure"
    ? "Use GPT 6.2 SOL to triage the latest failed jobs using redacted excerpts. For an actionable code failure, write a repair spec with evidence, scope and verification commands for a fresh OpenCode Go DeepSeek V4.1 Flash implementation subagent."
    : "Record the CI outcome and update the project status.";
  const prompt = [
    "Start a fresh /chief-of-staff session in home-repo.",
    `Project workspace: ${homeRepo}`,
    `Project wiki: ${join(homeRepo, "wiki", "index.md")}`,
    `Code repository: ${repository}. Use ${join(homeRepo, "AGENTS.md")} to locate its checkout and read its instructions before editing.`,
    `PR: ${prUrl}`,
    `Forgejo workflow run: ${runUrl} (ID ${run.id})`,
    `Conclusion: ${run.status}`,
    `PR head: ${eventHead}`,
    `Tested revision: ${/^[0-9a-f]{40}$/i.test(run.commit_sha ?? "") ? run.commit_sha : "unavailable"}`,
    "Recheck the PR and run in Forgejo and consult prior project receipts before acting.",
    nextAction,
  ].join("\n");
  return result("eligible", "Current head of an enrolled internal PR targeting main.", "verified", prompt);
}

const Report = Schema.Struct({
  decision: Schema.String, reason: Schema.String, signature: Schema.String, prompt: Schema.String,
});

workflow("forgejo-ci-dry-run", {
  version: 3,
  payload: WebhookRequest,
  returns: Report,
  triggers: [webhook("forgejo-ci-dry-run")],
}, Effect.fn(function* (request) {
  const report = yield* step("signature-eligibility-and-proposed-prompt", { returns: Report },
    Effect.tryPromise(() => inspectDelivery(request)));
  yield* title(`Forgejo CI dry run · ${report.decision}`);
  return report;
}));
