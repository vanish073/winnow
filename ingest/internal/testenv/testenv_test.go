package testenv

import (
	"bytes"
	"context"
	"sync"
	"testing"

	"github.com/minio/minio-go/v7"
)

// The stack tests run three packages at once, each test with its own bucket. SeaweedFS stores each
// bucket as its own collection and grows several volumes for a collection's first write, so with
// the server's default volume limit a few live buckets used every slot and the next write failed
// with "internal error" (bug 71). This writes to more buckets at once than the stack tests hold.
func TestManyBucketsAtOnceCanAllBeWritten(t *testing.T) {
	const buckets = 12
	envs := make([]*Env, buckets)
	for i := range envs {
		envs[i] = New(t)
	}
	var wg sync.WaitGroup
	errs := make([]error, buckets)
	for i, e := range envs {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if err := e.S3.MakeBucket(context.Background(), e.Bucket, minio.MakeBucketOptions{}); err != nil {
				errs[i] = err
				return
			}
			body := []byte("winnow")
			_, errs[i] = e.S3.PutObject(context.Background(), e.Bucket, "k", bytes.NewReader(body), int64(len(body)), minio.PutObjectOptions{})
		}()
	}
	wg.Wait()
	for i, err := range errs {
		if err != nil {
			t.Errorf("bucket %d (%s): %v", i, envs[i].Bucket, err)
		}
	}
}
