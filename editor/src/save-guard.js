// Save safety for the editor scene document.
//
// If the saved scene cannot be loaded (broken JSON, unsupported format,
// native sync failure), the editor must not save: the on-screen state is
// empty or partial, and saving would overwrite the original file with
// that. The one exception is a missing scene file (empty template),
// which is a fresh start where saving creates the file. The Tauri shell
// marks that case with a NO_SCENE_FILE error prefix and enforces the
// same block in save_scene, so this is not UI-only.
export function isMissingSceneError(error) {
  return String(error).includes('NO_SCENE_FILE:');
}

export function shouldBlockSaveAfterLoadError(error) {
  return !isMissingSceneError(error);
}

// A model whose file cannot be reloaded keeps its portable reference, so
// saving again writes the same source instead of null. The placeholder
// asset carries the reference until (unless) the model loads.
export function preservedModelAsset(source) {
  const name = String(source).split('/').pop() || String(source);
  const ext = name.includes('.') ? name.split('.').pop().toLowerCase() : '';
  return {name, format: ext.toUpperCase(), size: 0, sourcePath: source, root: null};
}
