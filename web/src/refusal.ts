// The errors of openkal as a person reads them.
const words = [
  "", "the request makes no sense", "not now", "it could not be read or written", "there is not enough memory",
  "there is no room left", "it is not permitted", "this is not provided here", "it is closed", "there is no such file",
  "it is there already", "the directory is not empty", "it is a directory", "it is not in a directory", "it is no program, or not one that can be started",
];

/** What was refused, why, and the name that a file led to where that is what the error is about. */
export function refusal(what: string, error: number, ledTo = ""): Error {
  return new Error(`${what}${ledTo && ledTo !== what ? ` leads to ${ledTo}` : ""}: ${words[error] || `error ${error}`}`);
}
